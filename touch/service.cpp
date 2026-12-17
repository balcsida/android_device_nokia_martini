/*
 * Copyright (C) 2019 The LineageOS Project
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "vendor.lineage.touch-service.martini"

#include <android-base/logging.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>

#include <string>

#include "KeyDisabler.h"

using ::aidl::vendor::lineage::touch::KeyDisabler;

int main() {
    ABinderProcess_setThreadPoolMaxThreadCount(0);
    std::shared_ptr<KeyDisabler> keyDisabler = ndk::SharedRefBase::make<KeyDisabler>();

    const std::string instance = std::string() + KeyDisabler::descriptor + "/default";
    binder_status_t status =
            AServiceManager_addService(keyDisabler->asBinder().get(), instance.c_str());
    if (status != STATUS_OK) {
        LOG(ERROR) << "Cannot register the key disabler HAL service: " << status;
        return 1;
    }

    LOG(INFO) << "Touch HAL service is ready.";
    ABinderProcess_joinThreadPool();

    LOG(ERROR) << "Touch HAL service failed to join thread pool.";
    return 1;
}
