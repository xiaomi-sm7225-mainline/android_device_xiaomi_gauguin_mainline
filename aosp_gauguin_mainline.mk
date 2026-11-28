#
# Plain AOSP product: only build/make/target makefiles plus this device.
# Nothing from vendor/lineage, so the tree can move to a pure AOSP checkout.
#

$(call inherit-product, $(SRC_TARGET_DIR)/product/core_64_bit_only.mk)
$(call inherit-product, $(SRC_TARGET_DIR)/product/full_base.mk)
$(call inherit-product, device/xiaomi/gauguin_mainline/device.mk)

PRODUCT_NAME := aosp_gauguin_mainline
PRODUCT_DEVICE := gauguin_mainline
PRODUCT_BRAND := Android
PRODUCT_MODEL := AOSP on Mi 10T Lite 5G (mainline)
PRODUCT_MANUFACTURER := Xiaomi
