/*
 * Vibrator HAL for the PM7250B LDO vibrator (pm8xxx-vibrator input device).
 *
 * Behaves like the QTI HAL of the 4.19 build on this LDO vibrator: on/off
 * with a completion callback, no amplitude control and no effects (the
 * framework falls back to its own waveforms), on time clamped to 50..15000 ms
 * (QPNP_VIB_MIN/MAX_PLAY_MS of the downstream leds-qpnp-vibrator-ldo driver).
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

static constexpr char kDeviceName[] = "pm8xxx_vib_ffmemless";
static constexpr int32_t kMinPlayMs = 50;
static constexpr int32_t kMaxPlayMs = 15000;
/*
 * pm8xxx-vibrator maps the magnitude to 1504 + 2048 * (magnitude >> 8) / 255 mV.
 * Downstream drives the motor at 3.0 V (qcom,vib-ldo-volt-uv = <3000000>), so
 * use 186 << 8, i.e. 2997 mV, instead of the driver's 3544 mV maximum.
 */
static constexpr uint16_t kMagnitude = 186 << 8;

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
    return 0;
}

int Vibrator::stop() {
    std::lock_guard<std::mutex> lock(mLock);
    if (mFd < 0) return -ENODEV;
    if (mEffectId < 0) return 0;

    struct input_event ev = {};
    ev.type = EV_FF;
    ev.code = mEffectId;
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
    *_aidl_return = IVibrator::CAP_ON_CALLBACK;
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

ndk::ScopedAStatus Vibrator::perform(Effect, EffectStrength,
                                     const std::shared_ptr<IVibratorCallback>&, int32_t*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getSupportedEffects(std::vector<Effect>* _aidl_return) {
    _aidl_return->clear();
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
