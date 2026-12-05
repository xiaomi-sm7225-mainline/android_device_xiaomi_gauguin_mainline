/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Vibrator HAL for the AW8624 LRA haptics driver (mainline aw8624 input
 * device, FF_RUMBLE in closed-loop CONT mode).
 *
 * On/off with a completion callback, no amplitude control. On time is capped
 * at 15000 ms.
 *
 * Predefined effects play the AW8624 SRAM waveforms of aw8624_haptic.bin as
 * FF_PERIODIC/FF_CUSTOM effects (custom_data[0] = waveform index), with the
 * effect to waveform mapping (effect id + 1) and the strength to gain levels
 * of the stock driver. DOUBLE_CLICK is left to the framework fallback: its
 * stock waveform (2) is empty.
 */

#define LOG_TAG "vibrator.gauguin"

#include "Vibrator.h"

#include <android-base/logging.h>
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <thread>

namespace aidl::android::hardware::vibrator {

static constexpr char kDeviceName[] = "aw8624_haptics";
static constexpr int32_t kMinPlayMs = 1;
static constexpr int32_t kMaxPlayMs = 15000;
/* The AW8624 driver uses a fixed drive level; any non-zero magnitude starts it. */
static constexpr uint16_t kMagnitude = 0xffff;

struct EffectWave {
    Effect effect;
    int16_t wave;
    int32_t lengthMs; /* waveform length at the 24 kHz RAM playback rate */
};

static constexpr EffectWave kEffects[] = {
        {Effect::CLICK, 1, 37},  {Effect::TICK, 3, 37},        {Effect::THUD, 4, 30},
        {Effect::POP, 5, 20},    {Effect::HEAVY_CLICK, 6, 31},
};

/* Magnitude -> driver gain (magnitude * 128 / 0x7fff): 30, 64 and 128 as stock */
static int16_t magnitudeFor(EffectStrength strength) {
    switch (strength) {
        case EffectStrength::LIGHT:
            return 0x1e00;
        case EffectStrength::MEDIUM:
            return 0x4000;
        default:
            return 0x7fff;
    }
}

static bool testBit(int bit, const uint8_t* array) {
    return array[bit / 8] & (1 << (bit % 8));
}

static ::android::base::unique_fd findDevice() {
    std::unique_ptr<DIR, decltype(&closedir)> dir(opendir("/dev/input"), closedir);
    if (!dir) {
        PLOG(ERROR) << "Cannot open /dev/input";
        return {};
    }
    while (struct dirent* ent = readdir(dir.get())) {
        if (strncmp(ent->d_name, "event", 5)) continue;
        std::string path = std::string("/dev/input/") + ent->d_name;
        ::android::base::unique_fd fd(TEMP_FAILURE_RETRY(open(path.c_str(), O_RDWR | O_CLOEXEC)));
        if (fd < 0) continue;
        char name[64] = {};
        if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) < 0) continue;
        if (strcmp(name, kDeviceName)) continue;
        uint8_t ffBits[(FF_MAX + 1) / 8] = {};
        if (ioctl(fd, EVIOCGBIT(EV_FF, sizeof(ffBits)), ffBits) < 0 ||
            !testBit(FF_RUMBLE, ffBits)) {
            LOG(ERROR) << path << " has no FF_RUMBLE";
            continue;
        }
        LOG(INFO) << "Using " << path << " (" << name << ")";
        return fd;
    }
    LOG(ERROR) << "No " << kDeviceName << " input device";
    return {};
}

Vibrator::Vibrator() : mFd(findDevice()) {}

int Vibrator::play(int32_t timeoutMs) {
    std::lock_guard<std::mutex> lock(mLock);
    if (mFd < 0) return -ENODEV;

    struct ff_effect effect = {};
    effect.type = FF_RUMBLE;
    effect.id = mEffectId;
    effect.u.rumble.strong_magnitude = kMagnitude;
    effect.replay.length = timeoutMs;
    if (ioctl(mFd, EVIOCSFF, &effect) < 0) {
        PLOG(ERROR) << "EVIOCSFF";
        return -errno;
    }
    mEffectId = effect.id;

    struct input_event ev = {};
    ev.type = EV_FF;
    ev.code = mEffectId;
    ev.value = 1;
    if (TEMP_FAILURE_RETRY(write(mFd, &ev, sizeof(ev))) != sizeof(ev)) {
        PLOG(ERROR) << "play";
        return -errno;
    }
    mLastId = mEffectId;
    return 0;
}

int Vibrator::playWave(int16_t wave, int16_t magnitude) {
    std::lock_guard<std::mutex> lock(mLock);
    if (mFd < 0) return -ENODEV;

    int16_t data[1] = {wave};
    struct ff_effect effect = {};
    effect.type = FF_PERIODIC;
    effect.id = mWaveEffectId;
    effect.u.periodic.waveform = FF_CUSTOM;
    effect.u.periodic.magnitude = magnitude;
    effect.u.periodic.custom_data = data;
    effect.u.periodic.custom_len = 1;
    if (ioctl(mFd, EVIOCSFF, &effect) < 0) {
        PLOG(ERROR) << "EVIOCSFF wave " << wave;
        return -errno;
    }
    mWaveEffectId = effect.id;

    struct input_event ev = {};
    ev.type = EV_FF;
    ev.code = mWaveEffectId;
    ev.value = 1;
    if (TEMP_FAILURE_RETRY(write(mFd, &ev, sizeof(ev))) != sizeof(ev)) {
        PLOG(ERROR) << "play wave";
        return -errno;
    }
    mLastId = mWaveEffectId;
    return 0;
}

int Vibrator::stop() {
    std::lock_guard<std::mutex> lock(mLock);
    if (mFd < 0) return -ENODEV;
    if (mLastId < 0) return 0;

    struct input_event ev = {};
    ev.type = EV_FF;
    ev.code = mLastId;
    ev.value = 0;
    if (TEMP_FAILURE_RETRY(write(mFd, &ev, sizeof(ev))) != sizeof(ev)) {
        PLOG(ERROR) << "stop";
        return -errno;
    }
    return 0;
}

static ndk::ScopedAStatus unsupported() {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Vibrator::getCapabilities(int32_t* _aidl_return) {
    *_aidl_return = IVibrator::CAP_ON_CALLBACK | IVibrator::CAP_PERFORM_CALLBACK;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Vibrator::off() {
    if (stop()) return ndk::ScopedAStatus::fromExceptionCode(EX_SERVICE_SPECIFIC);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Vibrator::on(int32_t timeoutMs,
                                const std::shared_ptr<IVibratorCallback>& callback) {
    timeoutMs = std::clamp(timeoutMs, kMinPlayMs, kMaxPlayMs);
    if (play(timeoutMs)) return ndk::ScopedAStatus::fromExceptionCode(EX_SERVICE_SPECIFIC);

    if (callback) {
        std::thread([callback, timeoutMs] {
            usleep(timeoutMs * 1000);
            if (!callback->onComplete().isOk()) LOG(ERROR) << "onComplete failed";
        }).detach();
    }
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Vibrator::perform(Effect effect, EffectStrength strength,
                                     const std::shared_ptr<IVibratorCallback>& callback,
                                     int32_t* _aidl_return) {
    const EffectWave* ew = nullptr;
    for (const auto& e : kEffects)
        if (e.effect == effect) ew = &e;
    if (!ew) return unsupported();
    if (strength != EffectStrength::LIGHT && strength != EffectStrength::MEDIUM &&
        strength != EffectStrength::STRONG)
        return unsupported();

    if (playWave(ew->wave, magnitudeFor(strength)))
        return ndk::ScopedAStatus::fromExceptionCode(EX_SERVICE_SPECIFIC);

    int32_t lengthMs = ew->lengthMs;
    if (callback) {
        std::thread([callback, lengthMs] {
            usleep(lengthMs * 1000);
            if (!callback->onComplete().isOk()) LOG(ERROR) << "onComplete failed";
        }).detach();
    }
    *_aidl_return = lengthMs;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Vibrator::getSupportedEffects(std::vector<Effect>* _aidl_return) {
    _aidl_return->clear();
    for (const auto& e : kEffects) _aidl_return->push_back(e.effect);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Vibrator::setAmplitude(float) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::setExternalControl(bool) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getCompositionDelayMax(int32_t*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getCompositionSizeMax(int32_t*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getSupportedPrimitives(std::vector<CompositePrimitive>* _aidl_return) {
    _aidl_return->clear();
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Vibrator::getPrimitiveDuration(CompositePrimitive, int32_t*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::compose(const std::vector<CompositeEffect>&,
                                     const std::shared_ptr<IVibratorCallback>&) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getSupportedAlwaysOnEffects(std::vector<Effect>* _aidl_return) {
    _aidl_return->clear();
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Vibrator::alwaysOnEnable(int32_t, Effect, EffectStrength) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::alwaysOnDisable(int32_t) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getResonantFrequency(float*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getQFactor(float*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getFrequencyResolution(float*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getFrequencyMinimum(float*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getBandwidthAmplitudeMap(std::vector<float>*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getPwlePrimitiveDurationMax(int32_t*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getPwleCompositionSizeMax(int32_t*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getSupportedBraking(std::vector<Braking>*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::composePwle(const std::vector<PrimitivePwle>&,
                                         const std::shared_ptr<IVibratorCallback>&) {
    return unsupported();
}

}  // namespace aidl::android::hardware::vibrator
