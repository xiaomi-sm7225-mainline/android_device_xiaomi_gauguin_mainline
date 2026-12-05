/*
 * AIDL GNSS HAL for gauguin on top of the QTI LocationAPI client.
 * Conversions follow hardware/qcom/sm7250/gps/android/2.1 (GnssAPIClient,
 * LocationUtil, Gnss) so the behaviour matches the official HIDL service.
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */
#define LOG_TAG "gnss-gauguin"

#include "Gnss.h"

#include <algorithm>
#include <sstream>
#include <time.h>

#include <android-base/logging.h>
#include <gps_extended_c.h>
#include <loc_misc_utils.h>

#include "GnssConfiguration.h"

namespace aidl::android::hardware::gnss {

namespace {

// RECURRENCE_SINGLE / MS_ASSISTED are emulated with a huge interval, as in
// the official GnssAPIClient: the framework stops the session after a fix.
constexpr uint32_t kSingleShotIntervalMs = 590u * 60 * 60 * 1000;

GnssConstellationType convertConstellation(GnssSvType type) {
    switch (type) {
        case GNSS_SV_TYPE_GPS:
            return GnssConstellationType::GPS;
        case GNSS_SV_TYPE_SBAS:
            return GnssConstellationType::SBAS;
        case GNSS_SV_TYPE_GLONASS:
            return GnssConstellationType::GLONASS;
        case GNSS_SV_TYPE_QZSS:
            return GnssConstellationType::QZSS;
        case GNSS_SV_TYPE_BEIDOU:
            return GnssConstellationType::BEIDOU;
        case GNSS_SV_TYPE_GALILEO:
            return GnssConstellationType::GALILEO;
        case GNSS_SV_TYPE_NAVIC:
            return GnssConstellationType::IRNSS;
        default:
            return GnssConstellationType::UNKNOWN;
    }
}

int convertSvid(const GnssSv& sv) {
    switch (sv.type) {
        case GNSS_SV_TYPE_GLONASS:
            // Orbital slot if known, else the frequency channel number + 92
            return isGloSlotUnknown(sv.svId) ? sv.gloFrequency + 92 : sv.svId - GLO_SV_PRN_MIN + 1;
        case GNSS_SV_TYPE_BEIDOU:
            return sv.svId - BDS_SV_PRN_MIN + 1;
        case GNSS_SV_TYPE_GALILEO:
            return sv.svId - GAL_SV_PRN_MIN + 1;
        case GNSS_SV_TYPE_NAVIC:
            return sv.svId - NAVIC_SV_PRN_MIN + 1;
        default:
            return sv.svId;
    }
}

GnssLocation convertLocation(const Location& in) {
    GnssLocation out;
    if (in.flags & LOCATION_HAS_LAT_LONG_BIT) {
        out.gnssLocationFlags |= GnssLocation::HAS_LAT_LONG;
        out.latitudeDegrees = in.latitude;
        out.longitudeDegrees = in.longitude;
    }
    if (in.flags & LOCATION_HAS_ALTITUDE_BIT) {
        out.gnssLocationFlags |= GnssLocation::HAS_ALTITUDE;
        out.altitudeMeters = in.altitude;
    }
    if (in.flags & LOCATION_HAS_SPEED_BIT) {
        out.gnssLocationFlags |= GnssLocation::HAS_SPEED;
        out.speedMetersPerSec = in.speed;
    }
    if (in.flags & LOCATION_HAS_BEARING_BIT) {
        out.gnssLocationFlags |= GnssLocation::HAS_BEARING;
        out.bearingDegrees = in.bearing;
    }
    if (in.flags & LOCATION_HAS_ACCURACY_BIT) {
        out.gnssLocationFlags |= GnssLocation::HAS_HORIZONTAL_ACCURACY;
        out.horizontalAccuracyMeters = in.accuracy;
    }
    if (in.flags & LOCATION_HAS_VERTICAL_ACCURACY_BIT) {
        out.gnssLocationFlags |= GnssLocation::HAS_VERTICAL_ACCURACY;
        out.verticalAccuracyMeters = in.verticalAccuracy;
    }
    if (in.flags & LOCATION_HAS_SPEED_ACCURACY_BIT) {
        out.gnssLocationFlags |= GnssLocation::HAS_SPEED_ACCURACY;
        out.speedAccuracyMetersPerSecond = in.speedAccuracy;
    }
    if (in.flags & LOCATION_HAS_BEARING_ACCURACY_BIT) {
        out.gnssLocationFlags |= GnssLocation::HAS_BEARING_ACCURACY;
        out.bearingAccuracyDegrees = in.bearingAccuracy;
    }
    out.timestampMillis = static_cast<int64_t>(in.timestamp);
    if (in.flags & LOCATION_HAS_ELAPSED_REAL_TIME) {
        out.elapsedRealtime.flags =
                ElapsedRealtime::HAS_TIMESTAMP_NS | ElapsedRealtime::HAS_TIME_UNCERTAINTY_NS;
        out.elapsedRealtime.timestampNs = in.elapsedRealTime;
        out.elapsedRealtime.timeUncertaintyNs = in.elapsedRealTimeUnc;
    }
    return out;
}

Location convertLocation(const GnssLocation& in) {
    Location out = {};
    out.size = sizeof(Location);
    if (in.gnssLocationFlags & GnssLocation::HAS_LAT_LONG) {
        out.flags |= LOCATION_HAS_LAT_LONG_BIT;
        out.latitude = in.latitudeDegrees;
        out.longitude = in.longitudeDegrees;
    }
    if (in.gnssLocationFlags & GnssLocation::HAS_ALTITUDE) {
        out.flags |= LOCATION_HAS_ALTITUDE_BIT;
        out.altitude = in.altitudeMeters;
    }
    if (in.gnssLocationFlags & GnssLocation::HAS_SPEED) {
        out.flags |= LOCATION_HAS_SPEED_BIT;
        out.speed = in.speedMetersPerSec;
    }
    if (in.gnssLocationFlags & GnssLocation::HAS_BEARING) {
        out.flags |= LOCATION_HAS_BEARING_BIT;
        out.bearing = in.bearingDegrees;
    }
    if (in.gnssLocationFlags & GnssLocation::HAS_HORIZONTAL_ACCURACY) {
        out.flags |= LOCATION_HAS_ACCURACY_BIT;
        out.accuracy = in.horizontalAccuracyMeters;
    }
    if (in.gnssLocationFlags & GnssLocation::HAS_VERTICAL_ACCURACY) {
        out.flags |= LOCATION_HAS_VERTICAL_ACCURACY_BIT;
        out.verticalAccuracy = in.verticalAccuracyMeters;
    }
    if (in.gnssLocationFlags & GnssLocation::HAS_SPEED_ACCURACY) {
        out.flags |= LOCATION_HAS_SPEED_ACCURACY_BIT;
        out.speedAccuracy = in.speedAccuracyMetersPerSecond;
    }
    if (in.gnssLocationFlags & GnssLocation::HAS_BEARING_ACCURACY) {
        out.flags |= LOCATION_HAS_BEARING_ACCURACY_BIT;
        out.bearingAccuracy = in.bearingAccuracyDegrees;
    }
    out.timestamp = static_cast<uint64_t>(in.timestampMillis);
    if (in.elapsedRealtime.flags & ElapsedRealtime::HAS_TIMESTAMP_NS) {
        out.flags |= LOCATION_HAS_ELAPSED_REAL_TIME;
        out.elapsedRealTime = in.elapsedRealtime.timestampNs;
        out.elapsedRealTimeUnc = static_cast<int64_t>(in.elapsedRealtime.timeUncertaintyNs);
    }
    return out;
}

ndk::ScopedAStatus unsupported() {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

}  // namespace

// GnssClient

GnssClient::GnssClient(Gnss* gnss) : LocationAPIClientBase(), mGnss(gnss) {
    LocationCallbacks cb = {};
    cb.size = sizeof(LocationCallbacks);
    cb.trackingCb = [this](Location l) { onTrackingCb(l); };
    cb.gnssSvCb = [this](GnssSvNotification sv) { onGnssSvCb(sv); };
    cb.gnssNmeaCb = [this](GnssNmeaNotification n) { onGnssNmeaCb(n); };
    locAPISetCallbacks(cb);
}

void GnssClient::onCapabilitiesCb(LocationCapabilitiesMask mask) {
    mGnss->reportCapabilities(mask);
}

void GnssClient::onTrackingCb(Location location) {
    mGnss->reportLocation(location);
}

void GnssClient::onGnssSvCb(GnssSvNotification sv) {
    mGnss->reportSvStatus(sv);
}

void GnssClient::onGnssNmeaCb(GnssNmeaNotification nmea) {
    mGnss->reportNmea(nmea);
}

void GnssClient::onStartTrackingCb(LocationError error) {
    if (error == LOCATION_ERROR_SUCCESS) {
        mGnss->reportStatus(IGnssCallback::GnssStatusValue::ENGINE_ON);
        mGnss->reportStatus(IGnssCallback::GnssStatusValue::SESSION_BEGIN);
    }
}

void GnssClient::onStopTrackingCb(LocationError error) {
    if (error == LOCATION_ERROR_SUCCESS) {
        mGnss->reportStatus(IGnssCallback::GnssStatusValue::SESSION_END);
        mGnss->reportStatus(IGnssCallback::GnssStatusValue::ENGINE_OFF);
    }
}

// Gnss

Gnss::Gnss() {
    mTrackingOptions = TrackingOptions();
    mTrackingOptions.size = sizeof(TrackingOptions);
    mTrackingOptions.minInterval = 1000;
    mTrackingOptions.mode = GNSS_SUPL_MODE_STANDALONE;

    // As the official service: bring the engine up before any client
    if (const GnssInterface* gi = gnssInterface()) gi->initialize();

    mControlClient = new LocationAPIControlClient();
    mConfiguration = ndk::SharedRefBase::make<GnssConfiguration>(mControlClient);

    // XTRA and network time go to the modem over a QMI LOC client of our own;
    // the official build leaves them to the closed xtra-daemon
    mQmi = std::make_shared<QmiLoc>([this] {
        if (mPsds) mPsds->requestDownload();
    });
    mPsds = ndk::SharedRefBase::make<GnssPsds>(mQmi);
}

const GnssInterface* Gnss::gnssInterface() {
    static const GnssInterface* sInterface = nullptr;
    static bool sFailed = false;
    if (sInterface == nullptr && !sFailed) {
        void* handle = nullptr;
        auto get = (GnssInterface * (*)()) dlGetSymFromLib(handle, "libgnss.so",
                                                            "getGnssInterface");
        sInterface = get ? get() : nullptr;
        if (sInterface == nullptr) {
            LOG(ERROR) << "libgnss.so getGnssInterface failed";
            sFailed = true;
        }
    }
    return sInterface;
}

std::shared_ptr<IGnssCallback> Gnss::callback() {
    std::lock_guard<std::mutex> lock(mMutex);
    return mCallback;
}

ndk::ScopedAStatus Gnss::setCallback(const std::shared_ptr<IGnssCallback>& callback) {
    if (callback == nullptr) return ndk::ScopedAStatus::fromExceptionCode(EX_NULL_POINTER);

    {
        std::lock_guard<std::mutex> lock(mMutex);
        mCallback = callback;
    }

    IGnssCallback::GnssSystemInfo info;
    info.yearOfHw = 2020;
    info.name = "QTI LocationAPI (gauguin AIDL)";
    callback->gnssSetSystemInfoCb(info);

    if (const GnssInterface* gi = gnssInterface()) {
        gi->odcpiInit([this](const OdcpiRequestInfo& r) { odcpiRequest(r); },
                      OdcpiPrioritytype::ODCPI_HANDLER_PRIORITY_LOW,
                      EMERGENCY_ODCPI | NON_EMERGENCY_ODCPI);
    }

    GnssClient* client;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (mClient == nullptr) mClient = new GnssClient(this);
        client = mClient;
    }
    if (mEnableId == 0) mEnableId = mControlClient->locAPIEnable(LOCATION_TECHNOLOGY_TYPE_GNSS);
    // Capabilities arrive through onCapabilitiesCb once LocationAPI is up
    (void)client;
    return ndk::ScopedAStatus::ok();
}

void Gnss::odcpiRequest(const OdcpiRequestInfo& request) {
    if (request.type != ODCPI_REQUEST_TYPE_START) return;
    if (auto cb = callback()) {
        // Emergency: device based hybrid location, not independent from GNSS
        cb->gnssRequestLocationCb(!request.isEmergencyMode, request.isEmergencyMode);
    }
}

ndk::ScopedAStatus Gnss::close() {
    stop();
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::start() {
    GnssClient* client;
    TrackingOptions options;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        client = mClient;
        mTracking = true;
        options = mTrackingOptions;
    }
    if (client == nullptr) return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_STATE);
    client->locAPIStartTracking(options);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::stop() {
    GnssClient* client;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        client = mClient;
        mTracking = false;
    }
    if (client != nullptr) client->locAPIStopTracking();
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::injectTime(int64_t timeMs, int64_t timeReferenceMs,
                                    int32_t uncertaintyMs) {
    // Network time (the official build has xtra-daemon inject NTP time); the
    // reference is elapsedRealtime when timeMs was valid
    struct timespec ts;
    clock_gettime(CLOCK_BOOTTIME, &ts);  // elapsedRealtime
    int64_t now = ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
    uint64_t utc = timeMs + (now - timeReferenceMs);
    mQmi->injectUtcTime(utc, std::max(uncertaintyMs, 0));
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::injectLocation(const GnssLocation& location) {
    if (const GnssInterface* gi = gnssInterface()) {
        gi->injectLocation(location.latitudeDegrees, location.longitudeDegrees,
                           location.horizontalAccuracyMeters);
    }
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::injectBestLocation(const GnssLocation& location) {
    if (const GnssInterface* gi = gnssInterface()) gi->odcpiInject(convertLocation(location));
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::deleteAidingData(GnssAidingData flags) {
    ::GnssAidingData data = {};
    data.sv.svTypeMask = GNSS_AIDING_DATA_SV_TYPE_GPS_BIT | GNSS_AIDING_DATA_SV_TYPE_GLONASS_BIT |
                         GNSS_AIDING_DATA_SV_TYPE_QZSS_BIT | GNSS_AIDING_DATA_SV_TYPE_BEIDOU_BIT |
                         GNSS_AIDING_DATA_SV_TYPE_GALILEO_BIT | GNSS_AIDING_DATA_SV_TYPE_NAVIC_BIT;
    data.posEngineMask = STANDARD_POSITIONING_ENGINE;
    const int f = static_cast<int>(flags);
    if (flags == GnssAidingData::ALL) {
        data.deleteAll = true;
    } else {
        if (f & static_cast<int>(GnssAidingData::EPHEMERIS))
            data.sv.svMask |= GNSS_AIDING_DATA_SV_EPHEMERIS_BIT;
        if (f & static_cast<int>(GnssAidingData::ALMANAC))
            data.sv.svMask |= GNSS_AIDING_DATA_SV_ALMANAC_BIT;
        if (f & static_cast<int>(GnssAidingData::POSITION))
            data.common.mask |= GNSS_AIDING_DATA_COMMON_POSITION_BIT;
        if (f & static_cast<int>(GnssAidingData::TIME))
            data.common.mask |= GNSS_AIDING_DATA_COMMON_TIME_BIT;
        if (f & static_cast<int>(GnssAidingData::IONO))
            data.sv.svMask |= GNSS_AIDING_DATA_SV_IONOSPHERE_BIT;
        if (f & static_cast<int>(GnssAidingData::UTC))
            data.common.mask |= GNSS_AIDING_DATA_COMMON_UTC_BIT;
        if (f & static_cast<int>(GnssAidingData::HEALTH))
            data.sv.svMask |= GNSS_AIDING_DATA_SV_HEALTH_BIT;
        if (f & static_cast<int>(GnssAidingData::SVDIR))
            data.sv.svMask |= GNSS_AIDING_DATA_SV_DIRECTION_BIT;
        if (f & static_cast<int>(GnssAidingData::SVSTEER))
            data.sv.svMask |= GNSS_AIDING_DATA_SV_STEER_BIT;
        if (f & static_cast<int>(GnssAidingData::SADATA))
            data.sv.svMask |= GNSS_AIDING_DATA_SV_SA_DATA_BIT;
        if (f & static_cast<int>(GnssAidingData::RTI))
            data.common.mask |= GNSS_AIDING_DATA_COMMON_RTI_BIT;
        if (f & static_cast<int>(GnssAidingData::CELLDB_INFO))
            data.common.mask |= GNSS_AIDING_DATA_COMMON_CELLDB_BIT;
    }
    mControlClient->locAPIGnssDeleteAidingData(data);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::setPositionMode(const PositionModeOptions& options) {
    TrackingOptions t;
    t.size = sizeof(TrackingOptions);
    t.minInterval = static_cast<uint32_t>(options.minIntervalMs);
    if (options.mode == GnssPositionMode::MS_ASSISTED ||
        options.recurrence == GnssPositionRecurrence::RECURRENCE_SINGLE)
        t.minInterval = kSingleShotIntervalMs;
    switch (options.mode) {
        case GnssPositionMode::MS_BASED:
            t.mode = GNSS_SUPL_MODE_MSB;
            break;
        case GnssPositionMode::MS_ASSISTED:
            t.mode = GNSS_SUPL_MODE_MSA;
            break;
        default:
            t.mode = GNSS_SUPL_MODE_STANDALONE;
            break;
    }
    if (options.lowPowerMode) t.powerMode = GNSS_POWER_MODE_M4;

    GnssClient* client;
    bool tracking;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mTrackingOptions = t;
        client = mClient;
        tracking = mTracking;
    }
    if (client != nullptr && tracking) client->locAPIUpdateTrackingOptions(t);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::startSvStatus() {
    std::lock_guard<std::mutex> lock(mMutex);
    mReportSv = true;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::stopSvStatus() {
    std::lock_guard<std::mutex> lock(mMutex);
    mReportSv = false;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::startNmea() {
    std::lock_guard<std::mutex> lock(mMutex);
    mReportNmea = true;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::stopNmea() {
    std::lock_guard<std::mutex> lock(mMutex);
    mReportNmea = false;
    return ndk::ScopedAStatus::ok();
}

void Gnss::reportCapabilities(LocationCapabilitiesMask mask) {
    auto cb = callback();
    if (cb == nullptr) return;

    int caps = 0;
    if (mask & (LOCATION_CAPABILITIES_TIME_BASED_TRACKING_BIT |
                LOCATION_CAPABILITIES_TIME_BASED_BATCHING_BIT |
                LOCATION_CAPABILITIES_DISTANCE_BASED_TRACKING_BIT |
                LOCATION_CAPABILITIES_DISTANCE_BASED_BATCHING_BIT))
        caps |= IGnssCallback::CAPABILITY_SCHEDULING;
    if (mask & LOCATION_CAPABILITIES_GNSS_MSB_BIT) caps |= IGnssCallback::CAPABILITY_MSB;
    if (mask & LOCATION_CAPABILITIES_GNSS_MSA_BIT) caps |= IGnssCallback::CAPABILITY_MSA;
    if (mask & LOCATION_CAPABILITIES_AGPM_BIT) caps |= IGnssCallback::CAPABILITY_LOW_POWER_MODE;
    // Geofencing, measurements, blocklist and corrections need extensions this
    // service does not provide yet: not advertised.
    LOG(INFO) << "LocationAPI capabilities 0x" << std::hex << mask << " -> 0x" << caps;
    cb->gnssSetCapabilitiesCb(caps);
}

void Gnss::reportLocation(const Location& location) {
    std::shared_ptr<IGnssCallback> cb;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (!mTracking) return;
        cb = mCallback;
    }
    if (cb) cb->gnssLocationCb(convertLocation(location));
}

void Gnss::reportSvStatus(const GnssSvNotification& in) {
    std::shared_ptr<IGnssCallback> cb;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (!mReportSv) return;
        cb = mCallback;
    }
    if (cb == nullptr) return;

    std::vector<IGnssCallback::GnssSvInfo> list(in.count);
    for (size_t i = 0; i < in.count; i++) {
        const GnssSv& sv = in.gnssSvs[i];
        auto& out = list[i];
        out.svid = convertSvid(sv);
        out.constellation = convertConstellation(sv.type);
        out.cN0Dbhz = sv.cN0Dbhz;
        out.basebandCN0DbHz = sv.basebandCarrierToNoiseDbHz;
        out.elevationDegrees = sv.elevation;
        out.azimuthDegrees = sv.azimuth;
        out.carrierFrequencyHz = static_cast<int64_t>(sv.carrierFrequencyHz);
        out.svFlag = 0;
        if (sv.gnssSvOptionsMask & GNSS_SV_OPTIONS_HAS_EPHEMER_BIT)
            out.svFlag |= static_cast<int>(IGnssCallback::GnssSvFlags::HAS_EPHEMERIS_DATA);
        if (sv.gnssSvOptionsMask & GNSS_SV_OPTIONS_HAS_ALMANAC_BIT)
            out.svFlag |= static_cast<int>(IGnssCallback::GnssSvFlags::HAS_ALMANAC_DATA);
        if (sv.gnssSvOptionsMask & GNSS_SV_OPTIONS_USED_IN_FIX_BIT)
            out.svFlag |= static_cast<int>(IGnssCallback::GnssSvFlags::USED_IN_FIX);
        if (sv.gnssSvOptionsMask & GNSS_SV_OPTIONS_HAS_CARRIER_FREQUENCY_BIT)
            out.svFlag |= static_cast<int>(IGnssCallback::GnssSvFlags::HAS_CARRIER_FREQUENCY);
    }
    cb->gnssSvStatusCb(list);
}

void Gnss::reportNmea(const GnssNmeaNotification& nmea) {
    std::shared_ptr<IGnssCallback> cb;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (!mReportNmea) return;
        cb = mCallback;
    }
    if (cb == nullptr || nmea.nmea == nullptr) return;

    std::stringstream ss{std::string(nmea.nmea)};
    std::string line;
    while (std::getline(ss, line, '\n')) {
        cb->gnssNmeaCb(static_cast<int64_t>(nmea.timestamp), line + "\n");
    }
}

void Gnss::reportStatus(IGnssCallback::GnssStatusValue status) {
    if (auto cb = callback()) cb->gnssStatusCb(status);
}

// Extensions

ndk::ScopedAStatus Gnss::getExtensionGnssConfiguration(
        std::shared_ptr<IGnssConfiguration>* _aidl_return) {
    *_aidl_return = mConfiguration;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::getExtensionPsds(std::shared_ptr<IGnssPsds>* _aidl_return) {
    *_aidl_return = mPsds;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::getExtensionGnssBatching(std::shared_ptr<IGnssBatching>* _aidl_return) {
    *_aidl_return = nullptr;
    return unsupported();
}

ndk::ScopedAStatus Gnss::getExtensionGnssGeofence(std::shared_ptr<IGnssGeofence>* _aidl_return) {
    *_aidl_return = nullptr;
    return unsupported();
}

ndk::ScopedAStatus Gnss::getExtensionGnssNavigationMessage(
        std::shared_ptr<IGnssNavigationMessageInterface>* _aidl_return) {
    *_aidl_return = nullptr;
    return unsupported();
}

ndk::ScopedAStatus Gnss::getExtensionMeasurementCorrections(
        std::shared_ptr<measurement_corrections::IMeasurementCorrectionsInterface>*
                _aidl_return) {
    *_aidl_return = nullptr;
    return unsupported();
}

// Extensions this service doesn't implement: the framework only checks the
// status (GnssPsdsAidl & co. would dereference a null binder), so fail them
ndk::ScopedAStatus Gnss::getExtensionGnssMeasurement(
        std::shared_ptr<IGnssMeasurementInterface>*) {
    return unsupported();
}

ndk::ScopedAStatus Gnss::getExtensionGnssPowerIndication(
        std::shared_ptr<IGnssPowerIndication>*) {
    return unsupported();
}

ndk::ScopedAStatus Gnss::getExtensionAGnss(std::shared_ptr<IAGnss>*) {
    return unsupported();
}

ndk::ScopedAStatus Gnss::getExtensionAGnssRil(std::shared_ptr<IAGnssRil>*) {
    return unsupported();
}

ndk::ScopedAStatus Gnss::getExtensionGnssDebug(std::shared_ptr<IGnssDebug>*) {
    return unsupported();
}

ndk::ScopedAStatus Gnss::getExtensionGnssVisibilityControl(
        std::shared_ptr<visibility_control::IGnssVisibilityControl>*) {
    return unsupported();
}

ndk::ScopedAStatus Gnss::getExtensionGnssAntennaInfo(std::shared_ptr<IGnssAntennaInfo>*) {
    return unsupported();
}

}  // namespace aidl::android::hardware::gnss
