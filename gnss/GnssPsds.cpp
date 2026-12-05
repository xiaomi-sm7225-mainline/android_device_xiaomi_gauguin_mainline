/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "gnss-gauguin"

#include "GnssPsds.h"

#include <aidl/android/hardware/gnss/IGnss.h>
#include <android-base/logging.h>

namespace aidl::android::hardware::gnss {

ndk::ScopedAStatus GnssPsds::injectPsdsData(PsdsType psdsType,
                                            const std::vector<uint8_t>& psdsData) {
    if (psdsType != PsdsType::LONG_TERM) {
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
    if (!mQmi->injectXtra(psdsData)) {
        return ndk::ScopedAStatus::fromServiceSpecificError(IGnss::ERROR_GENERIC);
    }
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus GnssPsds::setCallback(const std::shared_ptr<IGnssPsdsCallback>& callback) {
    std::lock_guard<std::mutex> lock(mMutex);
    mCallback = callback;
    return ndk::ScopedAStatus::ok();
}

void GnssPsds::requestDownload() {
    std::shared_ptr<IGnssPsdsCallback> cb;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        cb = mCallback;
    }
    if (cb) cb->downloadRequestCb(PsdsType::LONG_TERM);
}

}  // namespace aidl::android::hardware::gnss
