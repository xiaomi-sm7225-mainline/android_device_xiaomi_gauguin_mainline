/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "radio-data"

#include "RadioData.h"

#include <android-base/logging.h>

namespace aidl::android::hardware::radio::data {

using ::aidl::android::hardware::radio::RadioError;
using ::aidl::android::hardware::radio::RadioIndicationType;
using ::aidl::android::hardware::radio::RadioResponseInfo;
using ::aidl::android::hardware::radio::RadioResponseType;
using gauguin::data::Call;
using gauguin::data::CallParams;
using gauguin::data::FamilySettings;

namespace {

// QMAP mux IDs for data calls (one rmnet link each)
constexpr int kMaxCalls = 8;

// QMI WDS verbose call end reason type for 3GPP causes, which use the
// 3GPP TS 24.008/24.301 cause values, as DataCallFailCause does
constexpr int kVerbose3gpp = 6;

}  // namespace

RadioData::RadioData() : mWorker(&RadioData::worker, this) {}

RadioData::~RadioData() {
    {
        std::lock_guard<std::mutex> lk(mQueueLock);
        mExit = true;
    }
    mQueueCond.notify_all();
    mWorker.join();
}

void RadioData::post(std::function<void()> task) {
    {
        std::lock_guard<std::mutex> lk(mQueueLock);
        mQueue.push_back(std::move(task));
    }
    mQueueCond.notify_all();
}

void RadioData::worker() {
    for (;;) {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lk(mQueueLock);
            mQueueCond.wait(lk, [this] { return mExit || !mQueue.empty(); });
            if (mExit) return;
            task = std::move(mQueue.front());
            mQueue.pop_front();
        }
        task();
    }
}

std::shared_ptr<IRadioDataResponse> RadioData::response() {
    std::lock_guard<std::mutex> lk(mCallbackLock);
    return mResponse;
}

std::shared_ptr<IRadioDataIndication> RadioData::indication() {
    std::lock_guard<std::mutex> lk(mCallbackLock);
    return mIndication;
}

void RadioData::respond(
        int32_t serial, RadioError error,
        const std::function<void(const std::shared_ptr<IRadioDataResponse>&,
                                 const RadioResponseInfo&)>& f) {
    auto r = response();
    if (!r) {
        LOG(WARNING) << "no response callback for serial " << serial;
        return;
    }
    RadioResponseInfo info{.type = RadioResponseType::SOLICITED, .serial = serial, .error = error};
    f(r, info);
}

ndk::ScopedAStatus RadioData::setResponseFunctions(
        const std::shared_ptr<IRadioDataResponse>& response,
        const std::shared_ptr<IRadioDataIndication>& indication) {
    LOG(INFO) << "response functions set";
    std::lock_guard<std::mutex> lk(mCallbackLock);
    mResponse = response;
    mIndication = indication;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus RadioData::setupDataCall(int32_t serial, AccessNetwork accessNetwork,
                                            const DataProfileInfo& profile, bool roamingAllowed,
                                            DataRequestReason reason,
                                            const std::vector<LinkAddress>& /* addresses */,
                                            const std::vector<std::string>& /* dnses */,
                                            int32_t /* pduSessionId */,
                                            const std::optional<SliceInfo>& /* sliceInfo */,
                                            bool /* matchAllRuleAllowed */) {
    LOG(INFO) << "setupDataCall " << serial << " APN '" << profile.apn << "' network "
              << toString(accessNetwork) << " roaming allowed " << roamingAllowed << " reason "
              << toString(reason);
    post([this, serial, profile, reason] { doSetupDataCall(serial, profile, reason); });
    return ndk::ScopedAStatus::ok();
}

void RadioData::doSetupDataCall(int32_t serial, DataProfileInfo profile,
                                DataRequestReason reason) {
    SetupDataCallResult res;
    res.suggestedRetryTime = -1;

    auto fail = [&](DataCallFailCause cause) {
        res.cause = cause;
        respond(serial, RadioError::NONE, [&](auto& r, auto& info) {
            r->setupDataCallResponse(info, res);
        });
    };

    // No IWLAN here, so nothing to hand over from
    if (reason == DataRequestReason::HANDOVER) {
        fail(DataCallFailCause::IRAT_HANDOVER_FAILED);
        return;
    }

    int cid = 0;
    for (int i = 1; i <= kMaxCalls; i++) {
        if (!mCalls.count(i)) {
            cid = i;
            break;
        }
    }
    if (!cid) {
        fail(DataCallFailCause::INSUFFICIENT_RESOURCES);
        return;
    }

    // Registered by now; also bring the attach profile in line with roaming
    applyAttachApn();
    PdpProtocolType type = protocolFor(profile).value_or(profile.protocol);
    CallParams p;
    p.apn = profile.apn;
    // ApnAuthType and the QMI auth bitmask share their values
    p.auth = static_cast<int>(profile.authType);
    p.user = profile.user;
    p.password = profile.password;
    p.ipv4 = type == PdpProtocolType::IP || type == PdpProtocolType::IPV4V6;
    p.ipv6 = type == PdpProtocolType::IPV6 || type == PdpProtocolType::IPV4V6;
    if (!p.ipv4 && !p.ipv6) {
        fail(DataCallFailCause::UNKNOWN_PDP_ADDRESS_TYPE);
        return;
    }

    // The mux ID is the call ID
    auto call = std::make_unique<Call>(mModem, cid, cid);
    call->setLostHandler([this](Call* c) {
        int32_t id = c->cid();
        post([this, id] { onCallLost(id); });
    });
    int callEnd, vType, vReason;
    if (!call->start(p, &callEnd, &vType, &vReason)) {
        fail(vType == kVerbose3gpp && vReason > 0 ? static_cast<DataCallFailCause>(vReason)
                                                   : DataCallFailCause::ERROR_UNSPECIFIED);
        return;
    }

    // Report the family we actually got
    bool v4 = call->v4().up, v6 = call->v6().up;
    PdpProtocolType got = v4 && v6 ? PdpProtocolType::IPV4V6
                                   : v6 ? PdpProtocolType::IPV6 : PdpProtocolType::IP;
    res = result(*call, got);
    mCallTypes[cid] = got;
    mCalls[cid] = std::move(call);
    respond(serial, RadioError::NONE, [&](auto& r, auto& info) {
        r->setupDataCallResponse(info, res);
    });
    notifyCallList();
}

SetupDataCallResult RadioData::result(Call& call, PdpProtocolType type) {
    SetupDataCallResult r;
    r.cause = DataCallFailCause::NONE;
    r.suggestedRetryTime = -1;
    r.cid = call.cid();
    r.active = SetupDataCallResult::DATA_CONNECTION_STATUS_ACTIVE;
    r.type = type;
    r.ifname = call.ifname();
    for (const FamilySettings& s : {call.v4(), call.v6()}) {
        if (!s.up) continue;
        LinkAddress a;
        a.address = s.address.address + "/" + std::to_string(s.address.prefix);
        a.deprecationTime = INT64_MAX;
        a.expirationTime = INT64_MAX;
        r.addresses.push_back(a);
        r.dnses.insert(r.dnses.end(), s.dns.begin(), s.dns.end());
        if (!s.gateway.empty()) r.gateways.push_back(s.gateway);
    }
    // The rmnet link can carry less than the network allows (QMAP headers)
    unsigned linkMtu = mModem.linkMtu();
    auto mtu = [&](unsigned m) { return int(m && m < linkMtu ? m : linkMtu); };
    if (call.v4().up) r.mtuV4 = mtu(call.v4().mtu);
    if (call.v6().up) r.mtuV6 = mtu(call.v6().mtu);
    r.handoverFailureMode = SetupDataCallResult::HANDOVER_FAILURE_MODE_LEGACY;
    return r;
}

std::vector<SetupDataCallResult> RadioData::callList() {
    std::vector<SetupDataCallResult> list;
    for (auto& [cid, call] : mCalls)
        if (call->active()) list.push_back(result(*call, mCallTypes[cid]));
    return list;
}

void RadioData::notifyCallList() {
    auto ind = indication();
    if (ind) ind->dataCallListChanged(RadioIndicationType::UNSOLICITED, callList());
}

void RadioData::onCallLost(int32_t cid) {
    auto it = mCalls.find(cid);
    if (it == mCalls.end()) return;
    LOG(WARNING) << "call " << cid << " lost";
    it->second->stop();
    mCalls.erase(it);
    mCallTypes.erase(cid);
    notifyCallList();
}

ndk::ScopedAStatus RadioData::deactivateDataCall(int32_t serial, int32_t cid,
                                                 DataRequestReason reason) {
    LOG(INFO) << "deactivateDataCall " << serial << " cid " << cid << " reason "
              << toString(reason);
    post([this, serial, cid] { doDeactivate(serial, cid); });
    return ndk::ScopedAStatus::ok();
}

void RadioData::doDeactivate(int32_t serial, int32_t cid) {
    auto it = mCalls.find(cid);
    if (it == mCalls.end()) {
        respond(serial, RadioError::INVALID_CALL_ID,
                [](auto& r, auto& info) { r->deactivateDataCallResponse(info); });
        return;
    }
    it->second->stop();
    mCalls.erase(it);
    mCallTypes.erase(cid);
    respond(serial, RadioError::NONE,
            [](auto& r, auto& info) { r->deactivateDataCallResponse(info); });
    notifyCallList();
}

ndk::ScopedAStatus RadioData::getDataCallList(int32_t serial) {
    post([this, serial] {
        auto list = callList();
        respond(serial, RadioError::NONE,
                [&](auto& r, auto& info) { r->getDataCallListResponse(info, list); });
    });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus RadioData::setDataAllowed(int32_t serial, bool allow) {
    LOG(INFO) << "setDataAllowed " << allow;
    respond(serial, RadioError::NONE,
            [](auto& r, auto& info) { r->setDataAllowedResponse(info); });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus RadioData::setDataProfile(int32_t serial,
                                             const std::vector<DataProfileInfo>& profiles) {
    LOG(INFO) << "setDataProfile: " << profiles.size() << " profiles";
    respond(serial, RadioError::NONE,
            [](auto& r, auto& info) { r->setDataProfileResponse(info); });
    return ndk::ScopedAStatus::ok();
}

// The APN's protocol at home, its roaming protocol when roaming; nullopt
// while the modem is not registered (roaming state unknown)
std::optional<PdpProtocolType> RadioData::protocolFor(const DataProfileInfo& profile) {
    auto roaming = mModem.isRoaming();
    if (!roaming) {
        LOG(INFO) << "not registered, roaming state unknown";
        return std::nullopt;
    }
    PdpProtocolType type = *roaming ? profile.roamingProtocol : profile.protocol;
    LOG(INFO) << (*roaming ? "roaming" : "home") << ", protocol " << toString(type);
    return type;
}

ndk::ScopedAStatus RadioData::setInitialAttachApn(int32_t serial,
                                                  const std::optional<DataProfileInfo>& info) {
    LOG(INFO) << "setInitialAttachApn '" << (info ? info->apn : "") << "'";
    if (!info) {
        respond(serial, RadioError::NONE,
                [](auto& r, auto& i) { r->setInitialAttachApnResponse(i); });
        return ndk::ScopedAStatus::ok();
    }
    post([this, serial, info = *info] { doSetInitialAttachApn(serial, info); });
    return ndk::ScopedAStatus::ok();
}

// Into the modem's LTE attach profile (in its EFS); used at the next attach.
// Deferred until the modem is registered, since the protocol depends on
// roaming; rechecked at each data call setup, written only on a change.
void RadioData::doSetInitialAttachApn(int32_t serial, DataProfileInfo info) {
    mAttachApn = info;
    applyAttachApn();
    respond(serial, RadioError::NONE,
            [](auto& r, auto& i) { r->setInitialAttachApnResponse(i); });
}

bool RadioData::applyAttachApn() {
    if (!mAttachApn) return true;
    auto type = protocolFor(*mAttachApn);
    if (!type) return false;
    gauguin::data::Profile p;
    p.apn = mAttachApn->apn;
    switch (*type) {
        case PdpProtocolType::IP:
            p.pdpType = 0;
            break;
        case PdpProtocolType::IPV6:
            p.pdpType = 2;
            break;
        case PdpProtocolType::IPV4V6:
            p.pdpType = 3;
            break;
        default:
            LOG(ERROR) << "attach APN protocol " << toString(*type) << " not supported";
            return false;
    }
    // ApnAuthType and the QMI auth bitmask share their values
    p.auth = static_cast<int>(mAttachApn->authType);
    p.user = mAttachApn->user;
    p.password = mAttachApn->password;
    return mModem.setAttachProfile(p);
}

ndk::ScopedAStatus RadioData::setDataThrottling(int32_t serial, DataThrottlingAction,
                                                int64_t) {
    respond(serial, RadioError::REQUEST_NOT_SUPPORTED,
            [](auto& r, auto& info) { r->setDataThrottlingResponse(info); });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus RadioData::allocatePduSessionId(int32_t serial) {
    respond(serial, RadioError::REQUEST_NOT_SUPPORTED,
            [](auto& r, auto& info) { r->allocatePduSessionIdResponse(info, 0); });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus RadioData::releasePduSessionId(int32_t serial, int32_t) {
    respond(serial, RadioError::REQUEST_NOT_SUPPORTED,
            [](auto& r, auto& info) { r->releasePduSessionIdResponse(info); });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus RadioData::startHandover(int32_t serial, int32_t) {
    respond(serial, RadioError::REQUEST_NOT_SUPPORTED,
            [](auto& r, auto& info) { r->startHandoverResponse(info); });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus RadioData::cancelHandover(int32_t serial, int32_t) {
    respond(serial, RadioError::REQUEST_NOT_SUPPORTED,
            [](auto& r, auto& info) { r->cancelHandoverResponse(info); });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus RadioData::getSlicingConfig(int32_t serial) {
    respond(serial, RadioError::REQUEST_NOT_SUPPORTED,
            [](auto& r, auto& info) { r->getSlicingConfigResponse(info, {}); });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus RadioData::startKeepalive(int32_t serial, const KeepaliveRequest&) {
    respond(serial, RadioError::REQUEST_NOT_SUPPORTED,
            [](auto& r, auto& info) { r->startKeepaliveResponse(info, {}); });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus RadioData::stopKeepalive(int32_t serial, int32_t) {
    respond(serial, RadioError::REQUEST_NOT_SUPPORTED,
            [](auto& r, auto& info) { r->stopKeepaliveResponse(info); });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus RadioData::responseAcknowledgement() {
    return ndk::ScopedAStatus::ok();
}

}  // namespace aidl::android::hardware::radio::data
