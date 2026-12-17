/*
 * Copyright (C) 2019 The LineageOS Project
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Lumia 930: the capacitive keys are the Synaptics F1A 0D buttons, as on the
 * Lumia 1520. The touch driver turns their interrupt on or off through its
 * 0dbutton sysfs attribute (1 = keys on). Based on the oppo msm8974-common
 * KeyDisabler.
 */

#define LOG_TAG "KeyDisablerService"

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/strings.h>

#include "KeyDisabler.h"

namespace aidl {
namespace vendor {
namespace lineage {
namespace touch {

constexpr const char kControlPath[] = "/sys/devices/f9924000.i2c/i2c-2/2-004b/0dbutton";

ndk::ScopedAStatus KeyDisabler::getEnabled(bool* _aidl_return) {
    std::string buf;

    if (!::android::base::ReadFileToString(kControlPath, &buf)) {
        LOG(ERROR) << "Failed to read " << kControlPath;
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }

    *_aidl_return = ::android::base::Trim(buf) == "0";
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus KeyDisabler::setEnabled(bool enabled) {
    if (!::android::base::WriteStringToFile((enabled ? "0" : "1"), kControlPath)) {
        LOG(ERROR) << "Failed to write " << kControlPath;
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }

    return ndk::ScopedAStatus::ok();
}

}  // namespace touch
}  // namespace lineage
}  // namespace vendor
}  // namespace aidl
