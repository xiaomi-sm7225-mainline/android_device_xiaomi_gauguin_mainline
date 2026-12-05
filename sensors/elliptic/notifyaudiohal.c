/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * libnotifyaudiohal: the audio side of the Elliptic ultrasound proximity
 * sensor (sensors.elliptic.so, a stock blob).
 *
 * The sensor library calls elliptic_notify_audio_hal() with an audio HAL
 * parameter, "ultrasound-proximity=1" when the sensor is activated and "=0"
 * when it is deactivated. The stock library passes it to the stock audio HAL
 * through a socket. Our audio HAL does not run the ultrasound streams, so
 * publish the state in vendor.audio.primary.ultrasound instead; init starts
 * us-proximity and the mixer script for it. The other parameters (cover
 * detection, calibration) are not used by our sensor configuration.
 */
#define LOG_TAG "notifyaudiohal"

#include <stdbool.h>
#include <string.h>

#include <log/log.h>
#include <sys/system_properties.h>

#define PROXIMITY_KEY "ultrasound-proximity="
#define STATE_PROPERTY "vendor.audio.primary.ultrasound"

bool elliptic_ultrasound_supported(void)
{
    return true;
}

int elliptic_notify_audio_hal(const char *param)
{
    const char *value;

    if (!param)
        return -1;
    ALOGI("%s", param);

    if (strncmp(param, PROXIMITY_KEY, strlen(PROXIMITY_KEY)))
        return 0;
    value = param + strlen(PROXIMITY_KEY);
    if (strcmp(value, "0") && strcmp(value, "1")) {
        ALOGE("unexpected value in %s", param);
        return -1;
    }
    if (__system_property_set(STATE_PROPERTY, value)) {
        ALOGE("cannot set %s to %s", STATE_PROPERTY, value);
        return -1;
    }
    return 0;
}
