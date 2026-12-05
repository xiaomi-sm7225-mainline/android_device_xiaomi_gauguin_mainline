#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

#
# LineageOS for the Xiaomi Mi 10T Lite 5G (gauguin) on a mainline-based 6.18
# kernel. Same hardware enablement as aosp_gauguin_mainline (device.mk), plus
# the LineageOS phone product (apps, LineageParts, branding) and the device
# overlays of the official 4.19 build (device/xiaomi/gauguin), see
# overlay-lineage/README.md.
#

# Bootanimation size, read by vendor/lineage/config/common.mk
TARGET_SCREEN_WIDTH := 1080
TARGET_SCREEN_HEIGHT := 2400

# No camera support on the mainline kernel (out of scope): skip Aperture
PRODUCT_NO_CAMERA := true

$(call inherit-product, $(SRC_TARGET_DIR)/product/core_64_bit_only.mk)
$(call inherit-product, $(SRC_TARGET_DIR)/product/full_base_telephony.mk)
$(call inherit-product, device/xiaomi/gauguin_mainline/device.mk)
$(call inherit-product, vendor/lineage/config/common_full_phone.mk)

# Device overlays ported from the official 4.19 build
PRODUCT_PACKAGES += \
    CarrierConfigOverlayGauguinMainline \
    FrameworksOverlayGauguinMainline \
    LauncherOverlayGauguinMainline \
    LineageSdkOverlayGauguinMainline \
    LineageSettingsProviderOverlayGauguinMainline \
    SettingsOverlayGauguinMainline \
    SystemUIOverlayGauguinMainline \
    TelephonyOverlayGauguinMainline

# Per-variant overlays, selected at runtime by ro.boot.hwc (set by ABL)
PRODUCT_PACKAGES += \
    SettingsOverlayM2007J17CGauguinMainline \
    SettingsOverlayM2007J17GGauguinMainline \
    SettingsOverlayM2007J17IGauguinMainline \
    SettingsProviderOverlayM2007J17CGauguinMainline \
    SettingsProviderOverlayM2007J17GGauguinMainline \
    SettingsProviderOverlayM2007J17IGauguinMainline \
    WifiOverlayM2007J17CGauguinMainline \
    WifiOverlayM2007J17GGauguinMainline \
    WifiOverlayM2007J17IGauguinMainline

# Keep userdebug debuggable (ro.debuggable=1: "Rooted debugging" / adb root
# for kernel logs and vendor data), unlike official builds, which are not.
# vendor/lineage/config/common.mk sets PRODUCT_NOT_DEBUGGABLE_IN_USERDEBUG
# unless WITH_ADB_INSECURE is defined, and a product cannot clear an inherited
# single-value variable. WITH_ADB_INSECURE also writes ro.adb.secure=0 to
# system_ext; product properties load later, so adb authorization stays on.
# No su: root only through adb root.
WITH_ADB_INSECURE := true
PRODUCT_PRODUCT_PROPERTIES += ro.adb.secure=1

PRODUCT_NAME := lineage_gauguin_mainline
PRODUCT_DEVICE := gauguin_mainline
PRODUCT_BRAND := Xiaomi
PRODUCT_MODEL := Mi 10T Lite 5G
PRODUCT_MANUFACTURER := Xiaomi
