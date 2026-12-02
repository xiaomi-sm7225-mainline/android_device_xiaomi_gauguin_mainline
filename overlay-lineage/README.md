# Device overlays for lineage_gauguin_mainline

Copied from the official LineageOS 4.19 tree (`device/xiaomi/gauguin/overlay`,
branch lineage-24.0). Module names get a `GauguinMainline` suffix and package
names a `.mainline` suffix, so both trees can be parsed side by side.

Values are kept as they are, except for entries that need hardware support
the mainline build does not have yet. They come back in the step that adds
that support:

| Overlay | Removed entries | Back with |
|---|---|---|
| Frameworks | `config_enableHapticTextHandle` | vibrator (step 2) |
| Frameworks | `config_automatic_brightness_available`, `config_autoBrightness*` | light sensor (step 3) |
| Frameworks | `config_availableColorModes`, `config_accessibilityColorMode`, `config_displayComposition*`, `config_enableWcgMode` | colour modes are not exposed by drm_hwcomposer |
| Frameworks | `config_intrusiveNotificationLed` | lights (step 2) |
| Frameworks | `config_doze*`, `config_screenBrightnessDoze*` | display doze (step 2) |
| Frameworks | `config_supportDoubleTapWake` | touch gestures (step 2) |
| Frameworks | `config_enableWifiDisplay` | no Wi-Fi Display stack |
| Frameworks | `config_sustainedPerformanceModeSupported` | power HAL (step 2) |
| Frameworks | `config_powerDecoupleAutoSuspendModeFromDisplay` | kept at the AOSP default, which the standby measurements were made with |
| Frameworks | `config_supportAudioSourceUnprocessed` | not offered by our audio HAL configuration |
| Frameworks | `config_useDevInputEventForAudioJack` | already set by `overlay/` (both products) |
| LineageSdk | `config_deviceLightCapabilities` | lights (step 2) |
| Settings | `config_vibration_supported_intensity_levels` | vibrator (step 2) |
| Settings | `config_show_smooth_display` | 60/120 Hz switching (step 2) |
| Settings | `config_show_battery_cycle_count` | once the health HAL reports it |
| SystemUI | `doze_display_state_supported`, `config_vibrateOnIconAnimation` | doze, vibrator (step 2) |

Not taken over: Aperture (no camera), NFC (step 4), WifiOverlayGauguin
(qcacld driver features; `rro_overlays/GauguinWifiOverlay` is tuned for ath10k).

The official device.mk never installs LineageSdkOverlayGauguin and
LineageSettingsProviderOverlayGauguin; this product does.

The power profile's CPU frequency tables match the mainline OPP tables
exactly (checked on the phone, 2026-12-02).
