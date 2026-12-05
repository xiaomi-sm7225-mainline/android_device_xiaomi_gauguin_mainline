/*
 * Mapping as in hardware/qcom/sm7250/gps/android/2.1/GnssConfiguration.cpp.
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */
#define LOG_TAG "gnss-gauguin"

#include "GnssConfiguration.h"

#include <android-base/logging.h>

namespace aidl::android::hardware::gnss {

ndk::ScopedAStatus GnssConfiguration::update(const GnssConfig& config) {
    mControl->locAPIGnssUpdateConfig(config);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus GnssConfiguration::setSuplVersion(int version) {
    GnssConfig c{};
    c.size = sizeof(GnssConfig);
    c.flags = GNSS_CONFIG_FLAGS_SUPL_VERSION_VALID_BIT;
    switch (version) {
        case 0x00020004:
            c.suplVersion = GNSS_CONFIG_SUPL_VERSION_2_0_4;
            break;
        case 0x00020002:
            c.suplVersion = GNSS_CONFIG_SUPL_VERSION_2_0_2;
            break;
        case 0x00020000:
            c.suplVersion = GNSS_CONFIG_SUPL_VERSION_2_0_0;
            break;
        case 0x00010000:
            c.suplVersion = GNSS_CONFIG_SUPL_VERSION_1_0_0;
            break;
        default:
            LOG(ERROR) << "invalid SUPL version 0x" << std::hex << version;
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
    return update(c);
}

ndk::ScopedAStatus GnssConfiguration::setSuplMode(int mode) {
    GnssConfig c{};
    c.size = sizeof(GnssConfig);
    c.flags = GNSS_CONFIG_FLAGS_SUPL_MODE_BIT;
    if (mode & SUPL_MODE_MSB) c.suplModeMask |= GNSS_CONFIG_SUPL_MODE_MSB_BIT;
    if (mode & SUPL_MODE_MSA) c.suplModeMask |= GNSS_CONFIG_SUPL_MODE_MSA_BIT;
    return update(c);
}

ndk::ScopedAStatus GnssConfiguration::setLppProfile(int lppProfile) {
    GnssConfig c{};
    c.size = sizeof(GnssConfig);
    c.flags = GNSS_CONFIG_FLAGS_LPP_PROFILE_VALID_BIT;
    if (lppProfile & LPP_PROFILE_USER_PLANE)
        c.lppProfileMask |= GNSS_CONFIG_LPP_PROFILE_USER_PLANE_BIT;
    if (lppProfile & LPP_PROFILE_CONTROL_PLANE)
        c.lppProfileMask |= GNSS_CONFIG_LPP_PROFILE_CONTROL_PLANE_BIT;
    return update(c);
}

ndk::ScopedAStatus GnssConfiguration::setGlonassPositioningProtocol(int protocol) {
    GnssConfig c{};
    c.size = sizeof(GnssConfig);
    c.flags = GNSS_CONFIG_FLAGS_AGLONASS_POSITION_PROTOCOL_VALID_BIT;
    if (protocol & GLONASS_POS_PROTOCOL_RRC_CPLANE)
        c.aGlonassPositionProtocolMask |= GNSS_CONFIG_RRC_CONTROL_PLANE_BIT;
    if (protocol & GLONASS_POS_PROTOCOL_RRLP_UPLANE)
        c.aGlonassPositionProtocolMask |= GNSS_CONFIG_RRLP_USER_PLANE_BIT;
    if (protocol & GLONASS_POS_PROTOCOL_LPP_UPLANE)
        c.aGlonassPositionProtocolMask |= GNSS_CONFIG_LLP_USER_PLANE_BIT;
    return update(c);
}

ndk::ScopedAStatus GnssConfiguration::setEmergencySuplPdn(bool enable) {
    GnssConfig c{};
    c.size = sizeof(GnssConfig);
    c.flags = GNSS_CONFIG_FLAGS_EM_PDN_FOR_EM_SUPL_VALID_BIT;
    c.emergencyPdnForEmergencySupl = enable ? GNSS_CONFIG_EMERGENCY_PDN_FOR_EMERGENCY_SUPL_YES
                                            : GNSS_CONFIG_EMERGENCY_PDN_FOR_EMERGENCY_SUPL_NO;
    return update(c);
}

ndk::ScopedAStatus GnssConfiguration::setEsExtensionSec(int seconds) {
    GnssConfig c{};
    c.size = sizeof(GnssConfig);
    c.flags = GNSS_CONFIG_FLAGS_EMERGENCY_EXTENSION_SECONDS_BIT;
    c.emergencyExtensionSeconds = seconds < 0 ? 0 : static_cast<uint32_t>(seconds);
    return update(c);
}

ndk::ScopedAStatus GnssConfiguration::setBlocklist(const std::vector<BlocklistedSource>&) {
    // Satellite blocklist capability is not advertised
    return ndk::ScopedAStatus::ok();
}

}  // namespace aidl::android::hardware::gnss
