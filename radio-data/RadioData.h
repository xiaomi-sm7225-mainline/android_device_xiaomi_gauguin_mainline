/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <aidl/android/hardware/radio/data/BnRadioData.h>

#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

#include "DataCall.h"

namespace aidl::android::hardware::radio::data {

class RadioData : public BnRadioData {
  public:
    RadioData();
    ~RadioData() override;

    ndk::ScopedAStatus allocatePduSessionId(int32_t serial) override;
    ndk::ScopedAStatus cancelHandover(int32_t serial, int32_t callId) override;
    ndk::ScopedAStatus deactivateDataCall(int32_t serial, int32_t cid,
                                          DataRequestReason reason) override;
    ndk::ScopedAStatus getDataCallList(int32_t serial) override;
    ndk::ScopedAStatus getSlicingConfig(int32_t serial) override;
    ndk::ScopedAStatus releasePduSessionId(int32_t serial, int32_t id) override;
    ndk::ScopedAStatus responseAcknowledgement() override;
    ndk::ScopedAStatus setDataAllowed(int32_t serial, bool allow) override;
    ndk::ScopedAStatus setDataProfile(int32_t serial,
                                      const std::vector<DataProfileInfo>& profiles) override;
    ndk::ScopedAStatus setDataThrottling(int32_t serial, DataThrottlingAction action,
                                         int64_t completionDurationMillis) override;
    ndk::ScopedAStatus setInitialAttachApn(int32_t serial,
                                           const std::optional<DataProfileInfo>& info) override;
    ndk::ScopedAStatus setResponseFunctions(
            const std::shared_ptr<IRadioDataResponse>& response,
            const std::shared_ptr<IRadioDataIndication>& indication) override;
    ndk::ScopedAStatus setupDataCall(int32_t serial, AccessNetwork accessNetwork,
                                     const DataProfileInfo& dataProfileInfo, bool roamingAllowed,
                                     DataRequestReason reason,
                                     const std::vector<LinkAddress>& addresses,
                                     const std::vector<std::string>& dnses, int32_t pduSessionId,
                                     const std::optional<SliceInfo>& sliceInfo,
                                     bool matchAllRuleAllowed) override;
    ndk::ScopedAStatus startHandover(int32_t serial, int32_t callId) override;
    ndk::ScopedAStatus startKeepalive(int32_t serial, const KeepaliveRequest& keepalive) override;
    ndk::ScopedAStatus stopKeepalive(int32_t serial, int32_t sessionHandle) override;

  private:
    // QMI requests block (call setup up to a minute), so they run here, in
    // order, instead of on the binder threads
    void post(std::function<void()> task);
    void worker();

    void doSetupDataCall(int32_t serial, DataProfileInfo profile, DataRequestReason reason);
    void doDeactivate(int32_t serial, int32_t cid);
    void doSetInitialAttachApn(int32_t serial, DataProfileInfo info);
    std::optional<PdpProtocolType> protocolFor(const DataProfileInfo& profile);
    bool applyAttachApn();
    void onCallLost(int32_t cid);

    std::vector<SetupDataCallResult> callList();
    SetupDataCallResult result(gauguin::data::Call& call, PdpProtocolType type);
    void notifyCallList();

    std::shared_ptr<IRadioDataResponse> response();
    std::shared_ptr<IRadioDataIndication> indication();
    void respond(int32_t serial, ::aidl::android::hardware::radio::RadioError error,
                 const std::function<void(const std::shared_ptr<IRadioDataResponse>&,
                                          const ::aidl::android::hardware::radio::RadioResponseInfo&)>& f);

    gauguin::data::Modem mModem;

    std::mutex mCallbackLock;
    std::shared_ptr<IRadioDataResponse> mResponse;
    std::shared_ptr<IRadioDataIndication> mIndication;

    // Worker thread only
    std::map<int32_t, std::unique_ptr<gauguin::data::Call>> mCalls;
    std::map<int32_t, PdpProtocolType> mCallTypes;
    // The framework's attach APN; applied once the roaming state is known
    std::optional<DataProfileInfo> mAttachApn;

    std::mutex mQueueLock;
    std::condition_variable mQueueCond;
    std::deque<std::function<void()>> mQueue;
    bool mExit = false;
    std::thread mWorker;
};

}  // namespace aidl::android::hardware::radio::data
