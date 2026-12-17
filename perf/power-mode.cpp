/*
 * Copyright (C) 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Device modes of the QTI power HAL (qtipower mode_ext_lib). Battery Saver
 * (Mode::LOW_POWER) goes to the perf lock library, which then uses the Power
 * save profile whatever the user's choice is (perflock.c). Every other mode
 * is left to the HAL.
 */

#define LOG_TAG "martini-power-mode"

#include <dlfcn.h>

#include <string>

#include <aidl/android/hardware/power/Mode.h>
#include <android-base/logging.h>
#include <android-base/properties.h>

namespace aidl {
namespace android {
namespace hardware {
namespace power {
namespace impl {

using ::aidl::android::hardware::power::Mode;

typedef void (*set_low_power_t)(int);

/* The library the HAL loaded for its perf locks: dlopen gives the same instance */
static set_low_power_t findSetLowPower() {
    std::string lib = ::android::base::GetProperty("ro.vendor.extension_library", "");
    if (lib.empty()) return nullptr;

    void* handle = dlopen(lib.c_str(), RTLD_NOW);
    if (!handle) {
        LOG(ERROR) << "dlopen " << lib << ": " << dlerror();
        return nullptr;
    }
    auto fn = reinterpret_cast<set_low_power_t>(dlsym(handle, "perflock_set_low_power"));
    if (!fn) LOG(ERROR) << lib << " has no perflock_set_low_power";
    return fn;
}

bool isDeviceSpecificModeSupported(Mode type, bool* _aidl_return) {
    if (type != Mode::LOW_POWER) return false;
    *_aidl_return = true;
    return true;
}

bool setDeviceSpecificMode(Mode type, bool enabled) {
    if (type != Mode::LOW_POWER) return false;

    static const set_low_power_t setLowPower = findSetLowPower();
    if (setLowPower) setLowPower(enabled ? 1 : 0);
    return true;
}

}  // namespace impl
}  // namespace power
}  // namespace hardware
}  // namespace android
}  // namespace aidl
