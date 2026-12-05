/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

// QMI LOC client of our own next to the QTI stack's, for what that stack
// leaves to the closed xtra-daemon: XTRA injection and network time.
#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <vector>

#include "qmi_loc.h"

namespace aidl::android::hardware::gnss {

class QmiLoc {
  public:
    // onXtraRequest: the modem asks for fresh XTRA data
    explicit QmiLoc(std::function<void()> onXtraRequest);
    ~QmiLoc();

    bool injectXtra(const std::vector<uint8_t>& data);
    bool injectUtcTime(uint64_t utcMs, uint32_t uncMs);

  private:
    bool open();
    void startOpener();
    // send and wait for the request's indication; returns its status
    bool sendAndWait(uint32_t id, const void* req, uint16_t partNum = 0);

    static void eventCb(locClientHandleType, uint32_t id, const locClientEventIndUnionType payload,
                        void* cookie);
    static void respCb(locClientHandleType, uint32_t id, const locClientRespIndUnionType payload,
                       uint32_t size, void* cookie);
    static void errorCb(locClientHandleType, locClientErrorEnumType error, void* cookie);

    std::function<void()> mOnXtraRequest;
    std::mutex mMutex;  // one request at a time
    std::mutex mIndMutex;
    std::condition_variable mIndCv;
    locClientHandleType mHandle = nullptr;
    uint32_t mWaitId = 0;
    bool mIndReceived = false;
    bool mHandleDead = false;
    std::atomic<bool> mOpening = false;
    qmiLocStatusEnumT_v02 mIndStatus = eQMI_LOC_SUCCESS_V02;
    uint16_t mIndPart = 0;
};

}  // namespace aidl::android::hardware::gnss
