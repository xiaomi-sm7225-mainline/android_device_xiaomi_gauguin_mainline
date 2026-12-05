// SPDX-FileCopyrightText: The LineageOS Project
// SPDX-License-Identifier: Apache-2.0
/*
 * Health HAL for gauguin with the mainline kernel.
 *
 * There is no PM7250B charger (SMB5) or fuel gauge (QG) driver in mainline,
 * so the kernel exposes no battery power_supply. USB presence comes from the
 * TCPM power supply (handled by the generic BatteryMonitor). This service
 * fills in the battery from the PM7250B ADC5 channels:
 *   vbat_sns  battery voltage (uV)
 *   die_temp  PMIC die temperature (milli-degC), used as the battery
 *             temperature until the battery thermistor channel is supported.
 *             (chg_temp is not usable: with USB unplugged the charger is off
 *             and it reads bogus high values, which made Android shut down
 *             with "shutdown,thermal,battery".)
 * and estimates the level from the battery profile's OCV table
 * (ocv_table.h). The estimate reads high while charging (IR drop).
 *
 * Stopgap until proper SMB5/QG drivers exist: with a kernel that has the QG
 * fuel gauge (a power_supply of type Battery), the generic BatteryMonitor
 * reads everything from it and this service changes nothing.
 */

#include <dirent.h>

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/parseint.h>
#include <android-base/strings.h>
#include <android/binder_interface_utils.h>
#include <health-impl/ChargerUtils.h>
#include <health-impl/Health.h>
#include <health/utils.h>

#include "ocv_table.h"

using aidl::android::hardware::health::BatteryHealth;
using aidl::android::hardware::health::BatteryStatus;
using aidl::android::hardware::health::charger::ChargerCallback;
using aidl::android::hardware::health::charger::ChargerModeMain;
using aidl::android::hardware::health::HalHealthLoop;
using aidl::android::hardware::health::Health;
using aidl::android::hardware::health::HealthInfo;

namespace {

constexpr const char* kIioRoot = "/sys/bus/iio/devices";
// PM7250B (SID 2) ADC5
constexpr const char* kAdcName = "pmic@2:adc@3100";
constexpr int kDesignCapacityUah = 4820000;

std::string FindAdcDir() {
    std::unique_ptr<DIR, decltype(&closedir)> dir(opendir(kIioRoot), closedir);
    if (!dir) return {};
    while (struct dirent* e = readdir(dir.get())) {
        if (!android::base::StartsWith(e->d_name, "iio:device")) continue;
        std::string path = std::string(kIioRoot) + "/" + e->d_name;
        std::string name;
        if (android::base::ReadFileToString(path + "/name", &name) &&
            android::base::Trim(name).find(kAdcName) != std::string::npos)
            return path;
    }
    return {};
}

// A kernel battery power_supply (e.g. the PM7250B QG fuel gauge)
bool HaveKernelBattery() {
    constexpr const char* kPsyRoot = "/sys/class/power_supply";
    std::unique_ptr<DIR, decltype(&closedir)> dir(opendir(kPsyRoot), closedir);
    if (!dir) return false;
    while (struct dirent* e = readdir(dir.get())) {
        if (e->d_name[0] == '.') continue;
        std::string type;
        if (android::base::ReadFileToString(
                    std::string(kPsyRoot) + "/" + e->d_name + "/type", &type) &&
            android::base::Trim(type) == "Battery")
            return true;
    }
    return false;
}

bool ReadInt(const std::string& path, int* out) {
    std::string s;
    return android::base::ReadFileToString(path, &s) &&
           android::base::ParseInt(android::base::Trim(s), out);
}

int OcvToPercent(int mv) {
    constexpr size_t n = sizeof(kOcvTable) / sizeof(kOcvTable[0]);
    if (mv >= kOcvTable[0].mv) return kOcvTable[0].pct;
    for (size_t i = 1; i < n; i++) {
        const OcvPoint& hi = kOcvTable[i - 1];
        const OcvPoint& lo = kOcvTable[i];
        if (mv >= lo.mv) {
            if (hi.mv == lo.mv) return lo.pct;
            return lo.pct + (mv - lo.mv) * (hi.pct - lo.pct) / (hi.mv - lo.mv);
        }
    }
    return kOcvTable[n - 1].pct;
}

class HealthGauguin : public Health {
  public:
    using Health::Health;

  protected:
    void UpdateHealthInfo(HealthInfo* info) override {
        if (kernel_battery_ < 0) {
            kernel_battery_ = HaveKernelBattery();
            if (kernel_battery_) LOG(INFO) << "using the kernel battery power supply";
        }
        if (kernel_battery_) return;

        if (adc_dir_.empty()) adc_dir_ = FindAdcDir();
        if (adc_dir_.empty()) {
            LOG(WARNING) << "PM7250B ADC not found";
            return;
        }

        int vbat_uv;
        if (!ReadInt(adc_dir_ + "/in_voltage_vbat_sns_input", &vbat_uv)) return;
        int mv = vbat_uv / 1000;
        // Smooth out load spikes
        avg_mv_ = avg_mv_ ? (avg_mv_ * 3 + mv) / 4 : mv;

        int level = std::clamp(OcvToPercent(avg_mv_), 0, 100);
        bool plugged = info->chargerAcOnline || info->chargerUsbOnline ||
                       info->chargerWirelessOnline || info->chargerDockOnline;

        info->batteryPresent = true;
        info->batteryLevel = level;
        info->batteryVoltageMillivolts = mv;
        info->batteryHealth = BatteryHealth::GOOD;
        info->batteryTechnology = "Li-ion";
        info->batteryFullChargeUah = kDesignCapacityUah;
        info->batteryFullChargeDesignCapacityUah = kDesignCapacityUah;
        info->batteryChargeCounterUah = kDesignCapacityUah / 100 * level;
        if (!plugged)
            info->batteryStatus = BatteryStatus::DISCHARGING;
        else
            info->batteryStatus = level >= 100 ? BatteryStatus::FULL : BatteryStatus::CHARGING;

        // Never let a bogus reading trigger a thermal shutdown: accept
        // -20..70 C, otherwise keep the last good value.
        int temp_mc;
        if (ReadInt(adc_dir_ + "/in_temp_die_temp_input", &temp_mc) &&
            temp_mc > -20000 && temp_mc < 70000)
            temp_tenths_ = temp_mc / 100;
        else
            LOG(WARNING) << "ignoring PMIC temperature reading";
        info->batteryTemperatureTenthsCelsius = temp_tenths_;
    }

  private:
    int kernel_battery_ = -1;
    std::string adc_dir_;
    int avg_mv_ = 0;
    int temp_tenths_ = 250;
};

}  // namespace

int main(int argc, char** argv) {
    auto config = std::make_unique<healthd_config>();
    ::android::hardware::health::InitHealthdConfig(config.get());
    auto binder = ndk::SharedRefBase::make<HealthGauguin>("default", std::move(config));
    if (argc >= 2 && argv[1] == std::string_view("--charger")) {
        // Off-mode charging: draw the charger animation (vendor.charger).
        return ChargerModeMain(binder, std::make_shared<ChargerCallback>(binder));
    }
    LOG(INFO) << "Starting gauguin health HAL.";
    auto loop = std::make_shared<HalHealthLoop>(binder, binder);
    return loop->StartLoop();
}
