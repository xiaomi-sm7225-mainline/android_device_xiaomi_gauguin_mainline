/*
 * AIDL GNSS HAL for gauguin on top of the QTI LocationAPI client.
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <mutex>

#include <aidl/android/hardware/gnss/BnGnss.h>
#include <aidl/android/hardware/gnss/IGnssCallback.h>
#include <LocationAPIClientBase.h>
#include <location_interface.h>

#include "GnssPsds.h"
#include "QmiLoc.h"

namespace aidl::android::hardware::gnss {

class Gnss;

// One LocationAPI client for tracking, satellites and NMEA
class GnssClient : public LocationAPIClientBase {
  public:
    explicit GnssClient(Gnss* gnss);
    ~GnssClient() override = default;

    void onCapabilitiesCb(LocationCapabilitiesMask mask) override;
    void onTrackingCb(Location location) override;
    void onGnssSvCb(GnssSvNotification sv) override;
    void onGnssNmeaCb(GnssNmeaNotification nmea) override;
    void onStartTrackingCb(LocationError error) override;
    void onStopTrackingCb(LocationError error) override;

  private:
    Gnss* mGnss;
};

class Gnss : public BnGnss {
  public:
    Gnss();

    ndk::ScopedAStatus setCallback(const std::shared_ptr<IGnssCallback>& callback) override;
    ndk::ScopedAStatus close() override;
    ndk::ScopedAStatus start() override;
    ndk::ScopedAStatus stop() override;
    ndk::ScopedAStatus injectTime(int64_t timeMs, int64_t timeReferenceMs,
                                  int32_t uncertaintyMs) override;
    ndk::ScopedAStatus injectLocation(const GnssLocation& location) override;
    ndk::ScopedAStatus injectBestLocation(const GnssLocation& location) override;
    ndk::ScopedAStatus deleteAidingData(GnssAidingData aidingDataFlags) override;
    ndk::ScopedAStatus setPositionMode(const PositionModeOptions& options) override;
    ndk::ScopedAStatus startSvStatus() override;
    ndk::ScopedAStatus stopSvStatus() override;
    ndk::ScopedAStatus startNmea() override;
    ndk::ScopedAStatus stopNmea() override;

    ndk::ScopedAStatus getExtensionPsds(std::shared_ptr<IGnssPsds>* _aidl_return) override;
    ndk::ScopedAStatus getExtensionGnssConfiguration(
            std::shared_ptr<IGnssConfiguration>* _aidl_return) override;
    ndk::ScopedAStatus getExtensionGnssMeasurement(
            std::shared_ptr<IGnssMeasurementInterface>* _aidl_return) override;
    ndk::ScopedAStatus getExtensionGnssPowerIndication(
            std::shared_ptr<IGnssPowerIndication>* _aidl_return) override;
    ndk::ScopedAStatus getExtensionGnssBatching(
            std::shared_ptr<IGnssBatching>* _aidl_return) override;
    ndk::ScopedAStatus getExtensionGnssGeofence(
            std::shared_ptr<IGnssGeofence>* _aidl_return) override;
    ndk::ScopedAStatus getExtensionGnssNavigationMessage(
            std::shared_ptr<IGnssNavigationMessageInterface>* _aidl_return) override;
    ndk::ScopedAStatus getExtensionAGnss(std::shared_ptr<IAGnss>* _aidl_return) override;
    ndk::ScopedAStatus getExtensionAGnssRil(std::shared_ptr<IAGnssRil>* _aidl_return) override;
    ndk::ScopedAStatus getExtensionGnssDebug(std::shared_ptr<IGnssDebug>* _aidl_return) override;
    ndk::ScopedAStatus getExtensionGnssVisibilityControl(
            std::shared_ptr<visibility_control::IGnssVisibilityControl>* _aidl_return) override;
    ndk::ScopedAStatus getExtensionGnssAntennaInfo(
            std::shared_ptr<IGnssAntennaInfo>* _aidl_return) override;
    ndk::ScopedAStatus getExtensionMeasurementCorrections(
            std::shared_ptr<measurement_corrections::IMeasurementCorrectionsInterface>*
                    _aidl_return) override;

    // From GnssClient (LocationAPI threads)
    void reportCapabilities(LocationCapabilitiesMask mask);
    void reportLocation(const Location& location);
    void reportSvStatus(const GnssSvNotification& sv);
    void reportNmea(const GnssNmeaNotification& nmea);
    void reportStatus(IGnssCallback::GnssStatusValue status);

  private:
    const GnssInterface* gnssInterface();
    std::shared_ptr<IGnssCallback> callback();
    void odcpiRequest(const OdcpiRequestInfo& request);

    std::mutex mMutex;
    std::shared_ptr<IGnssCallback> mCallback;
    GnssClient* mClient = nullptr;
    LocationAPIControlClient* mControlClient = nullptr;
    uint32_t mEnableId = 0;
    TrackingOptions mTrackingOptions;
    bool mTracking = false;
    bool mReportSv = true;
    bool mReportNmea = true;
    std::shared_ptr<IGnssConfiguration> mConfiguration;
    std::shared_ptr<GnssPsds> mPsds;
    std::shared_ptr<QmiLoc> mQmi;
};

}  // namespace aidl::android::hardware::gnss
