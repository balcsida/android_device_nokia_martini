/*
 * Copyright (C) 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "nfc-pn544"

#include <string>

#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <cutils/properties.h>
#include <log/log.h>

#include "Nfc.h"

using aidl::android::hardware::nfc::Nfc;

int main() {
    // One binder thread: the calls of the stack arrive in order.
    ABinderProcess_setThreadPoolMaxThreadCount(1);

    std::shared_ptr<Nfc> nfc = ndk::SharedRefBase::make<Nfc>();
    // persist.vendor.nfc.pn544.verbose 1 logs every NCI packet.
    nfc->setEnableVerboseLogging(property_get_bool("persist.vendor.nfc.pn544.verbose", false));

    const std::string instance = std::string(Nfc::descriptor) + "/default";
    binder_status_t status = AServiceManager_addService(nfc->asBinder().get(), instance.c_str());
    if (status != STATUS_OK) {
        ALOGE("could not register %s: %d", instance.c_str(), status);
        return 1;
    }
    ALOGI("NFC HAL for the PN544 is up");

    ABinderProcess_joinThreadPool();
    return 1;
}
