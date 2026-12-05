/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <aidl/android/hardware/gnss/BnGnssConfiguration.h>
#include <LocationAPIClientBase.h>

namespace aidl::android::hardware::gnss {

// Carrier/SUPL settings from the framework, passed on to the QTI engine
class GnssConfiguration : public BnGnssConfiguration {
  public:
    explicit GnssConfiguration(LocationAPIControlClient* control) : mControl(control) {}

    ndk::ScopedAStatus setSuplVersion(int version) override;
    ndk::ScopedAStatus setSuplMode(int mode) override;
    ndk::ScopedAStatus setLppProfile(int lppProfile) override;
    ndk::ScopedAStatus setGlonassPositioningProtocol(int protocol) override;
    ndk::ScopedAStatus setEmergencySuplPdn(bool enable) override;
    ndk::ScopedAStatus setEsExtensionSec(int emergencyExtensionSeconds) override;
    ndk::ScopedAStatus setBlocklist(const std::vector<BlocklistedSource>& blocklist) override;

  private:
    ndk::ScopedAStatus update(const GnssConfig& config);

    LocationAPIControlClient* mControl;
};

}  // namespace aidl::android::hardware::gnss
