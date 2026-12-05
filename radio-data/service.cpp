/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "radio-data"

#include <android-base/logging.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>

#include "RadioData.h"

using aidl::android::hardware::radio::data::RadioData;

int main() {
    android::base::InitLogging(nullptr, android::base::LogdLogger(android::base::RADIO));
    ABinderProcess_setThreadPoolMaxThreadCount(2);
    ABinderProcess_startThreadPool();

    // Data on the first SIM slot only; slot 2 stays with qcrild
    auto hal = ndk::SharedRefBase::make<RadioData>();
    const std::string instance = std::string(RadioData::descriptor) + "/slot1";
    CHECK_EQ(AServiceManager_addService(hal->asBinder().get(), instance.c_str()), STATUS_OK);
    LOG(INFO) << instance << " registered";

    ABinderProcess_joinThreadPool();
    return EXIT_FAILURE;
}
