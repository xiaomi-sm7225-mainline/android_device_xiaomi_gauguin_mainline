/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "gnss-gauguin"

#include "QmiLoc.h"

#include <thread>

#include <algorithm>
#include <chrono>
#include <cstring>

#include <android-base/logging.h>

namespace aidl::android::hardware::gnss {

static constexpr auto kIndTimeout = std::chrono::seconds(5);

QmiLoc::QmiLoc(std::function<void()> onXtraRequest) : mOnXtraRequest(std::move(onXtraRequest)) {
    // Never block the service start on the modem: locClientOpen() waits for
    // the modem's LOC service without a timeout (e.g. modem not started)
    startOpener();
}

QmiLoc::~QmiLoc() {
    if (mHandle) locClientClose(&mHandle);
}

void QmiLoc::startOpener() {
    if (mOpening.exchange(true)) return;
    std::thread([this] {
        static const locClientCallbacksType cbs = {
                .size = sizeof(locClientCallbacksType),
                .eventIndCb = eventCb,
                .respIndCb = respCb,
                .errorCb = errorCb,
        };
        locClientHandleType handle = nullptr;
        locClientStatusEnumType st = locClientOpen(
                QMI_LOC_EVENT_MASK_INJECT_PREDICTED_ORBITS_REQ_V02, &cbs, &handle, this);
        if (st != eLOC_CLIENT_SUCCESS) {
            LOG(ERROR) << "locClientOpen failed: " << st;
        } else {
            LOG(INFO) << "QMI LOC client open";
            std::lock_guard<std::mutex> lock(mMutex);
            mHandle = handle;
        }
        mOpening = false;
    }).detach();
}

// Called with mMutex held. Does not block: without a handle it starts the
// background open and fails this request.
bool QmiLoc::open() {
    bool dead;
    {
        std::lock_guard<std::mutex> lock(mIndMutex);
        dead = mHandleDead;
        mHandleDead = false;
    }
    if (dead && mHandle) locClientClose(&mHandle);
    if (mHandle) return true;

    LOG(WARNING) << "modem LOC service not connected (yet)";
    startOpener();
    return false;
}

void QmiLoc::eventCb(locClientHandleType, uint32_t id, const locClientEventIndUnionType,
                     void* cookie) {
    auto* self = static_cast<QmiLoc*>(cookie);
    if (id == QMI_LOC_EVENT_INJECT_PREDICTED_ORBITS_REQ_IND_V02) {
        LOG(INFO) << "modem requests XTRA data";
        if (self->mOnXtraRequest) self->mOnXtraRequest();
    }
}

void QmiLoc::respCb(locClientHandleType, uint32_t id, const locClientRespIndUnionType payload,
                    uint32_t, void* cookie) {
    auto* self = static_cast<QmiLoc*>(cookie);
    std::lock_guard<std::mutex> lock(self->mIndMutex);
    if (id != self->mWaitId || payload == nullptr) return;

    // Every indication we wait for starts with its status
    self->mIndStatus = *static_cast<const qmiLocStatusEnumT_v02*>(payload);
    if (id == QMI_LOC_INJECT_XTRA_DATA_IND_V02) {
        auto* ind = static_cast<const qmiLocInjectXtraDataIndMsgT_v02*>(payload);
        self->mIndPart = ind->partNum_valid ? ind->partNum : 0;
    }
    self->mIndReceived = true;
    self->mIndCv.notify_all();
}

void QmiLoc::errorCb(locClientHandleType, locClientErrorEnumType error, void* cookie) {
    auto* self = static_cast<QmiLoc*>(cookie);
    LOG(ERROR) << "QMI LOC client error " << error << ", reopening on next request";
    // The handle is dead (modem restart); close it outside the client's thread
    std::lock_guard<std::mutex> lock(self->mIndMutex);
    self->mHandleDead = true;
    self->mIndCv.notify_all();
}

bool QmiLoc::sendAndWait(uint32_t id, const void* req, uint16_t partNum) {
    std::unique_lock<std::mutex> lock(mIndMutex);
    mWaitId = id;
    mIndReceived = false;
    lock.unlock();

    locClientStatusEnumType st = locClientSendReq(mHandle, id, req);
    lock.lock();
    if (st != eLOC_CLIENT_SUCCESS) {
        mWaitId = 0;
        LOG(ERROR) << "request 0x" << std::hex << id << " failed: " << std::dec << st;
        return false;
    }
    bool got = mIndCv.wait_for(lock, kIndTimeout, [this] { return mIndReceived || mHandleDead; });
    got = got && mIndReceived;
    mWaitId = 0;
    if (!got) {
        LOG(ERROR) << "request 0x" << std::hex << id << ": no indication";
        return false;
    }
    if (mIndStatus != eQMI_LOC_SUCCESS_V02) {
        LOG(ERROR) << "request 0x" << std::hex << id << std::dec << " part " << partNum
                   << ": status " << mIndStatus;
        return false;
    }
    return true;
}

bool QmiLoc::injectXtra(const std::vector<uint8_t>& data) {
    std::lock_guard<std::mutex> lock(mMutex);
    if (data.empty() || !open()) return false;

    const size_t parts =
            (data.size() + QMI_LOC_MAX_XTRA_PART_LEN_V02 - 1) / QMI_LOC_MAX_XTRA_PART_LEN_V02;
    auto req = std::make_unique<qmiLocInjectXtraDataReqMsgT_v02>();
    for (size_t i = 0; i < parts; i++) {
        size_t off = i * QMI_LOC_MAX_XTRA_PART_LEN_V02;
        size_t len = std::min<size_t>(QMI_LOC_MAX_XTRA_PART_LEN_V02, data.size() - off);

        memset(req.get(), 0, sizeof(*req));
        req->totalSize = data.size();
        req->totalParts = parts;
        req->partNum = i + 1;
        req->partData_len = len;
        memcpy(req->partData, data.data() + off, len);
        req->formatType_valid = 1;
        req->formatType = eQMI_LOC_XTRA_DATA_V02;

        if (!sendAndWait(QMI_LOC_INJECT_XTRA_DATA_REQ_V02, req.get(), i + 1)) return false;
    }
    LOG(INFO) << "injected XTRA data, " << data.size() << " bytes in " << parts << " parts";
    return true;
}

bool QmiLoc::injectUtcTime(uint64_t utcMs, uint32_t uncMs) {
    std::lock_guard<std::mutex> lock(mMutex);
    if (!open()) return false;

    qmiLocInjectUtcTimeReqMsgT_v02 req = {};
    req.timeUtc = utcMs;
    req.timeUnc = uncMs;
    if (!sendAndWait(QMI_LOC_INJECT_UTC_TIME_REQ_V02, &req)) return false;
    LOG(INFO) << "injected UTC time, uncertainty " << uncMs << " ms";
    return true;
}

}  // namespace aidl::android::hardware::gnss
