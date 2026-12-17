/*
 * Copyright (C) 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "nfc-pn544"

#include "Nfc.h"

#include <log/log.h>

namespace aidl::android::hardware::nfc {

namespace {

::ndk::ScopedAStatus failed() {
    return ::ndk::ScopedAStatus::fromServiceSpecificError(static_cast<int32_t>(NfcStatus::FAILED));
}

}  // namespace

Nfc::Nfc() : mDeathRecipient(AIBinder_DeathRecipient_new(onClientDied)) {
    mController.setSinks(
            [this](const std::vector<uint8_t>& packet) {
                auto cb = callback();
                if (cb != nullptr && !cb->sendData(packet).isOk()) {
                    ALOGE("the stack did not take a packet");
                }
            },
            [this](pn544::HalEvent event, bool ok) {
                NfcEvent e = NfcEvent::ERROR;
                switch (event) {
                    case pn544::HalEvent::kOpenDone:
                        e = NfcEvent::OPEN_CPLT;
                        break;
                    case pn544::HalEvent::kCloseDone:
                        e = NfcEvent::CLOSE_CPLT;
                        break;
                    case pn544::HalEvent::kPostInitDone:
                        e = NfcEvent::POST_INIT_CPLT;
                        break;
                    case pn544::HalEvent::kPreDiscoverDone:
                        e = NfcEvent::PRE_DISCOVER_CPLT;
                        break;
                }
                auto cb = callback();
                if (cb != nullptr &&
                    !cb->sendEvent(e, ok ? NfcStatus::OK : NfcStatus::FAILED).isOk()) {
                    ALOGE("the stack did not take an event");
                }
            });
}

std::shared_ptr<INfcClientCallback> Nfc::callback() {
    std::lock_guard<std::mutex> lock(mLock);
    return mCallback;
}

// The NFC stack's process is gone: switch the chip off.
void Nfc::onClientDied(void* cookie) {
    Nfc* nfc = static_cast<Nfc*>(cookie);
    {
        std::lock_guard<std::mutex> lock(nfc->mLock);
        if (nfc->mCallback == nullptr || AIBinder_isAlive(nfc->mCallback->asBinder().get())) {
            return;
        }
        nfc->mCallback = nullptr;
    }
    ALOGW("the NFC stack died, closing the chip");
    nfc->mController.close();
}

::ndk::ScopedAStatus Nfc::open(const std::shared_ptr<INfcClientCallback>& clientCallback) {
    if (clientCallback == nullptr) return failed();
    {
        std::lock_guard<std::mutex> lock(mLock);
        mCallback = clientCallback;
    }
    AIBinder_linkToDeath(clientCallback->asBinder().get(), mDeathRecipient.get(), this);
    // OPEN_CPLT follows when the chip is up.
    mController.open();
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Nfc::close(NfcCloseType /*type*/) {
    std::shared_ptr<INfcClientCallback> cb = callback();
    if (cb == nullptr) return failed();
    // The chip is powered off for both kinds of close: with the phone off it
    // could only emulate a card, and that is not done here.
    mController.close();
    // CLOSE_CPLT has gone out when this returns.
    mController.flush();
    AIBinder_unlinkToDeath(cb->asBinder().get(), mDeathRecipient.get(), this);
    {
        std::lock_guard<std::mutex> lock(mLock);
        if (mCallback == cb) mCallback = nullptr;
    }
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Nfc::coreInitialized() {
    if (callback() == nullptr) return failed();
    mController.coreInitialized();
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Nfc::factoryReset() {
    // Nothing is kept between two runs.
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Nfc::getConfig(NfcConfig* _aidl_return) {
    NfcConfig config;
    config.nfaPollBailOutMode = false;
    // Presence of an ISO-DEP tag is checked with an empty I-block.
    config.presenceCheckAlgorithm = PresenceCheckAlgorithm::I_BLOCK;
    // The numbers the stack uses for what NCI 1.0 has no number for. The
    // controller reports ISO 15693 tags with the number given here; the rest
    // never shows up.
    config.nfaProprietaryCfg.protocol18092Active = static_cast<int8_t>(0x80);
    config.nfaProprietaryCfg.protocolBPrime = static_cast<int8_t>(0x81);
    config.nfaProprietaryCfg.protocolDual = static_cast<int8_t>(0x82);
    config.nfaProprietaryCfg.protocol15693 = static_cast<int8_t>(0x83);
    config.nfaProprietaryCfg.protocolKovio = static_cast<int8_t>(0x8A);
    config.nfaProprietaryCfg.protocolMifare = static_cast<int8_t>(0xFF);
    config.nfaProprietaryCfg.discoveryPollKovio = static_cast<int8_t>(0x77);
    config.nfaProprietaryCfg.discoveryPollBPrime = static_cast<int8_t>(0x74);
    config.nfaProprietaryCfg.discoveryListenBPrime = static_cast<int8_t>(0xF4);
    config.nfaProprietaryCfg.protocolChineseId = static_cast<int8_t>(0x84);
    // No card emulation: everything "routed" stays with the host.
    config.defaultOffHostRoute = 0x00;
    config.defaultOffHostRouteFelica = 0x00;
    config.defaultSystemCodeRoute = 0x00;
    config.defaultSystemCodePowerState = 0x00;
    config.defaultRoute = 0x00;
    config.defaultIsoDepRoute = 0x00;
    config.offHostESEPipeId = 0x00;
    config.offHostSIMPipeId = 0x00;
    config.t4tNfceeEnable = false;
    // The longest APDU the PN544 exchanges.
    config.maxIsoDepTransceiveLength = 261;
    *_aidl_return = config;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Nfc::powerCycle() {
    if (callback() == nullptr) return failed();
    // OPEN_CPLT follows when the chip is up again.
    mController.powerCycle();
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Nfc::preDiscover() {
    if (callback() == nullptr) return failed();
    mController.preDiscover();
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Nfc::write(const std::vector<uint8_t>& data, int32_t* _aidl_return) {
    if (callback() == nullptr) return failed();
    mController.write(data);
    *_aidl_return = static_cast<int32_t>(data.size());
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Nfc::setEnableVerboseLogging(bool enable) {
    mController.setVerbose(enable);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Nfc::isVerboseLoggingEnabled(bool* _aidl_return) {
    *_aidl_return = mController.verbose();
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Nfc::controlGranted(NfcStatus* _aidl_return) {
    // Control is never asked for.
    *_aidl_return = NfcStatus::OK;
    return ::ndk::ScopedAStatus::ok();
}

}  // namespace aidl::android::hardware::nfc
