/*
 * Copyright (C) 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <memory>
#include <mutex>
#include <vector>

#include <aidl/android/hardware/nfc/BnNfc.h>
#include <aidl/android/hardware/nfc/INfcClientCallback.h>

#include "NciController.h"

namespace aidl::android::hardware::nfc {

// The NFC HAL of the Lumia 930: Android's NCI packets go to the software NCI
// controller (NciController), its answers go back to the stack.
class Nfc : public BnNfc {
  public:
    Nfc();

    ::ndk::ScopedAStatus open(const std::shared_ptr<INfcClientCallback>& clientCallback) override;
    ::ndk::ScopedAStatus close(NfcCloseType type) override;
    ::ndk::ScopedAStatus coreInitialized() override;
    ::ndk::ScopedAStatus factoryReset() override;
    ::ndk::ScopedAStatus getConfig(NfcConfig* _aidl_return) override;
    ::ndk::ScopedAStatus powerCycle() override;
    ::ndk::ScopedAStatus preDiscover() override;
    ::ndk::ScopedAStatus write(const std::vector<uint8_t>& data, int32_t* _aidl_return) override;
    ::ndk::ScopedAStatus setEnableVerboseLogging(bool enable) override;
    ::ndk::ScopedAStatus isVerboseLoggingEnabled(bool* _aidl_return) override;
    ::ndk::ScopedAStatus controlGranted(NfcStatus* _aidl_return) override;

  private:
    static void onClientDied(void* cookie);
    std::shared_ptr<INfcClientCallback> callback();

    pn544::NciController mController;
    std::mutex mLock;
    std::shared_ptr<INfcClientCallback> mCallback;
    ::ndk::ScopedAIBinder_DeathRecipient mDeathRecipient;
};

}  // namespace aidl::android::hardware::nfc
