#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

#
# Plain AOSP product: only build/make/target makefiles plus this device.
# Nothing from vendor/lineage, so the tree can move to a pure AOSP checkout.
#

$(call inherit-product, $(SRC_TARGET_DIR)/product/core_64_bit_only.mk)
$(call inherit-product, $(SRC_TARGET_DIR)/product/full_base.mk)
$(call inherit-product, device/xiaomi/gauguin_mainline/device.mk)

# Built inside the LineageOS tree: its frameworks/base system server needs
# the Lineage platform jar (build/make media_system.mk lists it in
# PRODUCT_SYSTEM_SERVER_JARS and SystemServer.java references it). Only the
# self-contained SDK makefile; absent in a pure AOSP tree.
$(call inherit-product-if-exists, vendor/lineage/config/lineage_sdk_common.mk)
# Lineage frameworks/base reads LineageSettings in system_server
# (KeyGestureController); without the provider it throws an NPE.
ifneq ($(wildcard vendor/lineage/config/lineage_sdk_common.mk),)
PRODUCT_PACKAGES += LineageSettingsProvider
endif

PRODUCT_NAME := aosp_gauguin_mainline
PRODUCT_DEVICE := gauguin_mainline
PRODUCT_BRAND := Android
PRODUCT_MODEL := AOSP on Mi 10T Lite 5G (mainline)
PRODUCT_MANUFACTURER := Xiaomi
