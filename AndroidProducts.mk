#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

#
# Xiaomi Mi 10T Lite 5G (gauguin) on a mainline-based 6.18 kernel with an
# open graphics stack (Mesa freedreno, drm_hwcomposer, minigbm).
#

PRODUCT_MAKEFILES := \
    $(LOCAL_DIR)/aosp_gauguin_mainline.mk \
    $(LOCAL_DIR)/lineage_gauguin_mainline.mk

COMMON_LUNCH_CHOICES := \
    aosp_gauguin_mainline-cp2a-userdebug \
    lineage_gauguin_mainline-cp2a-userdebug
