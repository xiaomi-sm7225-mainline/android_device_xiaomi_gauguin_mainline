/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Stand-in for the QTI display libqservice: the only symbol the Qualcomm RIL
 * uses is IQService::asInterface(), applied to the "display.qservice" binder.
 * That service does not exist here (drm_hwcomposer, no QTI display HAL), so
 * the real implementation would return null as well.
 */
#include <binder/IBinder.h>
#include <binder/IInterface.h>
#include <utils/StrongPointer.h>

namespace qService {

class IQService : public android::IInterface {
  public:
    static android::sp<IQService> asInterface(const android::sp<android::IBinder>& binder);
};

android::sp<IQService> IQService::asInterface(const android::sp<android::IBinder>& /* binder */) {
    return nullptr;
}

}  // namespace qService
