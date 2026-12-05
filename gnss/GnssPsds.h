/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

// PSDS (XTRA) extension: the framework downloads the XTRA file
// (LONGTERM_PSDS_SERVER_*) and we inject it into the modem over QMI LOC.
#pragma once

#include <memory>
#include <mutex>

#include <aidl/android/hardware/gnss/BnGnssPsds.h>

#include "QmiLoc.h"

namespace aidl::android::hardware::gnss {

class GnssPsds : public BnGnssPsds {
  public:
    explicit GnssPsds(std::shared_ptr<QmiLoc> qmi) : mQmi(std::move(qmi)) {}

    ndk::ScopedAStatus injectPsdsData(PsdsType psdsType,
                                      const std::vector<uint8_t>& psdsData) override;
    ndk::ScopedAStatus setCallback(const std::shared_ptr<IGnssPsdsCallback>& callback) override;

    // the modem asked for fresh data
    void requestDownload();

  private:
    std::shared_ptr<QmiLoc> mQmi;
    std::mutex mMutex;
    std::shared_ptr<IGnssPsdsCallback> mCallback;
};

}  // namespace aidl::android::hardware::gnss
