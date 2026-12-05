#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

#
# Xiaomi Mi 10T Lite 5G (gauguin), mainline-based 6.18 kernel.
# Values marked "(Lineage tree)" come from device/xiaomi/gauguin/BoardConfig.mk
# for the same hardware; "(stock boot.img)" from unpack_bootimg of the
# phone's boot image.
#

DEVICE_PATH := device/xiaomi/gauguin_mainline

# Architecture (Lineage tree), 64-bit only
TARGET_ARCH := arm64
TARGET_ARCH_VARIANT := armv8-2a-dotprod
TARGET_CPU_ABI := arm64-v8a
TARGET_CPU_VARIANT := cortex-a55

TARGET_BOARD_PLATFORM := sm6350
TARGET_BOOTLOADER_BOARD_NAME := gauguin
TARGET_NO_BOOTLOADER := true
# Recovery: Lineage recovery on our kernel, same header v2 layout as boot
# plus the recovery DTBO (as the official build). 128 MiB partition.
BOARD_RECOVERYIMAGE_PARTITION_SIZE := 134217728
BOARD_INCLUDE_RECOVERY_DTBO := true
TARGET_RECOVERY_FSTAB := $(DEVICE_PATH)/recovery.fstab
TARGET_RECOVERY_PIXEL_FORMAT := BGRA_8888
# Also sets ro.sf.lcd_density; recovery picks its UI size bucket from it
TARGET_SCREEN_DENSITY := 440
# Cache partition (384 MiB, ext4): non-A/B OTA packages stash blocks there
BOARD_CACHEIMAGE_PARTITION_SIZE := 402653184
BOARD_CACHEIMAGE_FILE_SYSTEM_TYPE := ext4

# Kernel: prebuilt Image.gz + DTB from gauguin-6.18/scripts (see device.mk)
TARGET_NO_KERNEL := false
BOARD_BOOT_HEADER_VERSION := 2
BOARD_KERNEL_BASE := 0x00000000
BOARD_KERNEL_PAGESIZE := 4096
BOARD_INCLUDE_DTB_IN_BOOTIMG := true
BOARD_PREBUILT_DTBIMAGE_DIR := $(DEVICE_PATH)/prebuilts/dtb
BOARD_PREBUILT_DTBOIMAGE := $(DEVICE_PATH)/prebuilts/dtbo.img
# Offsets (stock boot.img)
BOARD_MKBOOTIMG_ARGS += \
    --header_version $(BOARD_BOOT_HEADER_VERSION) \
    --kernel_offset 0x00008000 \
    --ramdisk_offset 0x01000000 \
    --tags_offset 0x00000100 \
    --dtb_offset 0x01f00000

# ABL appends androidboot.boot_devices=soc/1d84000.ufshc (downstream path; the
# mainline node is soc@0/1d84000.ufshc). fs_mgr GetKernelCmdline() takes the
# first occurrence, and ours comes before ABL's.
# boot_part_uuid does not work here: init then treats only the SCSI LUN that
# holds "boot" (LUN 4, sde) as the boot device, strictly, while super,
# metadata and userdata are on LUN 0 (sda).
# firmware_class.path: msm requests the GPU firmware with a direct load,
# which does not fall back to ueventd's firmware_directories.
BOARD_KERNEL_CMDLINE := \
    androidboot.hardware=gauguin \
    firmware_class.path=/vendor/firmware/ \
    androidboot.boot_devices=soc@0/1d84000.ufshc \
    console=tty0 loglevel=6 printk.devkmsg=on \
    panic=5

# Partitions (Lineage tree)
# A-only device (no _a/_b partitions). build/make/core/board_config.mk
# defaults AB_OTA_UPDATER to true when unset, which also makes the super
# size check require the group to fit in half of super.
AB_OTA_UPDATER := false
BOARD_FLASH_BLOCK_SIZE := 262144
BOARD_BOOTIMAGE_PARTITION_SIZE := 134217728
BOARD_DTBOIMG_PARTITION_SIZE := 33554432
BOARD_USES_METADATA_PARTITION := true

BOARD_SUPER_PARTITION_SIZE := 9126805504
BOARD_SUPER_PARTITION_GROUPS := qti_dynamic_partitions
BOARD_QTI_DYNAMIC_PARTITIONS_SIZE := 9122611200
BOARD_QTI_DYNAMIC_PARTITIONS_PARTITION_LIST := system system_ext product vendor
BOARD_BUILD_SUPER_IMAGE_BY_DEFAULT := true

BOARD_SYSTEMIMAGE_FILE_SYSTEM_TYPE := erofs
TARGET_COPY_OUT_SYSTEM_EXT := system_ext
BOARD_SYSTEM_EXTIMAGE_FILE_SYSTEM_TYPE := erofs
TARGET_COPY_OUT_PRODUCT := product
BOARD_PRODUCTIMAGE_FILE_SYSTEM_TYPE := erofs
TARGET_COPY_OUT_VENDOR := vendor
BOARD_VENDORIMAGE_FILE_SYSTEM_TYPE := erofs

TARGET_USERIMAGES_USE_F2FS := true
BOARD_USERDATAIMAGE_FILE_SYSTEM_TYPE := f2fs

# VINTF / SELinux (permissive via cmdline for phase 1)
DEVICE_MANIFEST_FILE := $(DEVICE_PATH)/manifest.xml
DEVICE_FRAMEWORK_COMPATIBILITY_MATRIX_FILE += $(DEVICE_PATH)/nfc/framework_compatibility_matrix.xml
DEVICE_FRAMEWORK_COMPATIBILITY_MATRIX_FILE += $(DEVICE_PATH)/ril/framework_compatibility_matrix.xml
BOARD_VENDOR_SEPOLICY_DIRS += $(DEVICE_PATH)/sepolicy
# ims.apk's app domain (sepolicy-system/)
SYSTEM_EXT_PUBLIC_SEPOLICY_DIRS += $(DEVICE_PATH)/sepolicy-system/public
SYSTEM_EXT_PRIVATE_SEPOLICY_DIRS += $(DEVICE_PATH)/sepolicy-system/private

# The prebuilt kernel is copied with PRODUCT_COPY_FILES (like db845c)
BUILD_BROKEN_ELF_PREBUILT_PRODUCT_COPY_FILES := true

# Building inside the LineageOS tree: the Soong modules under vendor/lineage
# are parsed for every product and expand these lineageVarsPlugin variables
# (vendor/lineage/config/BoardConfigSoong.mk). Declare them, all empty except
# KERNEL_ARCH: our kernel is prebuilt, so Lineage's kernel build stays unused.
ifneq ($(wildcard vendor/lineage/config/BoardConfigSoong.mk),)
# vendor/lineage/build/tasks/kernel.mk (included for every product) requires a
# kernel to build or this; it then installs $(PRODUCT_OUT)/kernel from it.
TARGET_PREBUILT_KERNEL := $(DEVICE_PATH)/prebuilts/Image.gz
KERNEL_ARCH := arm64
$(call add_soong_config_namespace,lineageVarsPlugin)
$(foreach v,KERNEL_ARCH KERNEL_BUILD_OUT_PREFIX KERNEL_CROSS_COMPILE KERNEL_MAKE_CMD \
    KERNEL_MAKE_FLAGS KERNEL_PATH PATH_OVERRIDE_SOONG TARGET_KERNEL_CONFIG \
    TARGET_KERNEL_SOURCE TARGET_KERNEL_PLATFORM_TARGET TARGET_MAX_PAGE_SIZE_SUPPORTED \
    TARGET_PREBUILT_KERNEL_HEADERS,$(eval $(call add_soong_config_var,lineageVarsPlugin,$(v))))
endif

# Wi-Fi: ath10k (WCN3991) via nl80211, no vendor driver library
# Legacy Wi-Fi HAL: the fallback stub makes the AIDL HAL refuse to start
# ("Can not initialize the vendor function pointer table"). 'emulator'
# selects device/generic/goldfish libwifi-hal-emu, a generic nl80211
# implementation (wlan0/wlan1); qcwcn would need downstream vendor commands.
BOARD_WLAN_DEVICE := emulator
BOARD_WPA_SUPPLICANT_DRIVER := NL80211
BOARD_HOSTAPD_DRIVER := NL80211
WPA_SUPPLICANT_VERSION := VER_0_8_X
# Install wpa_supplicant's own init rc (aidl ISupplicant/default service)
WIFI_HIDL_UNIFIED_SUPPLICANT_SERVICE_RC_ENTRY := true

# Lineage platform services (profile, globalactions, health) need their contexts
include device/lineage/sepolicy/common/sepolicy.mk
include device/lineage/sepolicy/libperfmgr/sepolicy.mk
