#!/vendor/bin/sh
#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

# Hand the zones the thermal HAL monitors to the user_space governor: the HAL
# then programs their trip point and gets a uevent when it is crossed, instead
# of polling every 2 s. These zones have no cooling maps, so no kernel
# throttling is lost. trip_point_0_hyst is read-only for DT trips; the HAL
# config marks the trip as ignorable, so the kernel's 1 C hysteresis is used.
# Then start the HAL (android.hardware.thermal-service.pixel).
for z in /sys/class/thermal/thermal_zone*; do
    case "$(cat "$z/type")" in
    quiet-thermal)
        echo user_space > "$z/policy"
        # The HAL runs as system and moves the trip to the next threshold
        chown system:system "$z/trip_point_0_temp" ;;
    esac
done
# Cooling devices the HAL throttles (skin): big-core cpufreq
for c in /sys/class/thermal/cooling_device*; do
    case "$(cat "$c/type")" in
    cpufreq-cpu6)
        chown system:system "$c/cur_state" ;;
    esac
done
setprop vendor.thermal.link_ready 1
