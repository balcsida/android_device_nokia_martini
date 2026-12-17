/*
 * Copyright (C) 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "nfc-pn544"

#include "NciController.h"

#include <pthread.h>
#include <string.h>

#include <string>

#include <log/log.h>

namespace pn544 {

namespace {

// NCI 1.0 numbers. The names follow the specification.

// Message types
constexpr uint8_t kMtData = 0;
constexpr uint8_t kMtCommand = 1;
constexpr uint8_t kMtResponse = 2;
constexpr uint8_t kMtNotification = 3;

// Groups
constexpr uint8_t kGidCore = 0x0;
constexpr uint8_t kGidRf = 0x1;
constexpr uint8_t kGidNfcee = 0x2;
constexpr uint8_t kGidProp = 0xF;

// Core
constexpr uint8_t kCoreReset = 0x00;
constexpr uint8_t kCoreInit = 0x01;
constexpr uint8_t kCoreSetConfig = 0x02;
constexpr uint8_t kCoreGetConfig = 0x03;
constexpr uint8_t kCoreConnCreate = 0x04;
constexpr uint8_t kCoreConnClose = 0x05;
constexpr uint8_t kCoreConnCredits = 0x06;
constexpr uint8_t kCoreGenericError = 0x07;
constexpr uint8_t kCoreInterfaceError = 0x08;

// RF management
constexpr uint8_t kRfDiscoverMap = 0x00;
constexpr uint8_t kRfSetRouting = 0x01;
constexpr uint8_t kRfGetRouting = 0x02;
constexpr uint8_t kRfDiscover = 0x03;
constexpr uint8_t kRfDiscoverSelect = 0x04;
constexpr uint8_t kRfIntfActivated = 0x05;
constexpr uint8_t kRfDeactivate = 0x06;
constexpr uint8_t kRfT3tPolling = 0x08;
constexpr uint8_t kRfParameterUpdate = 0x0B;
constexpr uint8_t kRfIsoDepNakPresence = 0x10;

// NFCEE management
constexpr uint8_t kNfceeDiscover = 0x00;

// Android's own commands in the proprietary group
constexpr uint8_t kPropAndroid = 0x0C;
constexpr uint8_t kAndroidGetCaps = 0x00;
constexpr uint8_t kAndroidQueryPassiveObserve = 0x04;

// Status codes
constexpr uint8_t kStatusOk = 0x00;
constexpr uint8_t kStatusRejected = 0x01;
constexpr uint8_t kStatusRfFrameCorrupted = 0x02;
constexpr uint8_t kStatusFailed = 0x03;
constexpr uint8_t kStatusSyntaxError = 0x05;
constexpr uint8_t kStatusSemanticError = 0x06;
constexpr uint8_t kStatusUnknownGid = 0x07;
constexpr uint8_t kStatusUnknownOid = 0x08;
constexpr uint8_t kStatusInvalidParam = 0x09;
constexpr uint8_t kStatusNotSupported = 0x0B;
constexpr uint8_t kStatusActivationFailed = 0xA1;
constexpr uint8_t kStatusRfTransmissionError = 0xB0;
constexpr uint8_t kStatusRfTimeout = 0xB2;

// RF interfaces
constexpr uint8_t kIntfFrame = 0x01;
constexpr uint8_t kIntfIsoDep = 0x02;

// RF protocols. ISO 15693 has no number in NCI 1.0: this is the one
// Android's stack uses for it (NfcConfig.nfaProprietaryCfg.protocol15693).
constexpr uint8_t kProtoT1t = 0x01;
constexpr uint8_t kProtoT2t = 0x02;
constexpr uint8_t kProtoT3t = 0x03;
constexpr uint8_t kProtoIsoDep = 0x04;
constexpr uint8_t kProto15693 = 0x83;

// RF technologies and modes
constexpr uint8_t kModePollA = 0x00;
constexpr uint8_t kModePollB = 0x01;
constexpr uint8_t kModePollF = 0x02;
constexpr uint8_t kModePollV = 0x06;

// Deactivation
constexpr uint8_t kDeactIdle = 0x00;
constexpr uint8_t kDeactSleep = 0x01;
constexpr uint8_t kDeactSleepAf = 0x02;
constexpr uint8_t kDeactDiscovery = 0x03;
constexpr uint8_t kDeactReasonDhRequest = 0x00;

// Configuration parameters
constexpr uint8_t kParamTotalDuration = 0x00;
constexpr uint8_t kParamLfT3tMax = 0x52;

// The static RF connection, the only one there is.
constexpr uint8_t kRfConnId = 0x00;
// The one tag this controller reports at a time.
constexpr uint8_t kRfDiscoveryId = 0x01;
// Largest payload of one NCI packet.
constexpr size_t kMaxPayload = 255;

// WRITE command of a type 2 tag and the tag's 4-bit ACK.
constexpr uint8_t kT2tWrite = 0xA2;
constexpr uint8_t kT2tAck = 0x0A;

// READ command of a type 2 tag.
constexpr uint8_t kT2tRead = 0x30;

// Times to wait for a tag's answer, as the exponent n of 302 us * 2^n.
//
// The stack waits 150 ms for the answer to a type 2 command of its own (a
// READ above all, which is also its presence check), so the controller has
// to give up first: 77 ms. Other frames for a type 2 tag come from an app:
// 309 ms. An ISO-DEP tag gets 1.2 s, twice what the old stack gave it.
//
// No exchange may take much longer than that. The stack gives the controller
// 2 s to answer a command and ends its own process when the answer is late,
// and a command that arrives during an exchange waits for its end.
constexpr uint8_t kTimeoutT2tRead = 8;
constexpr uint8_t kTimeoutT2tOther = 10;
constexpr uint8_t kTimeoutIsoDep = 12;

std::string hex(const std::vector<uint8_t>& data) {
    static const char digits[] = "0123456789ABCDEF";
    std::string s;
    s.reserve(data.size() * 2);
    for (uint8_t b : data) {
        s += digits[b >> 4];
        s += digits[b & 0x0F];
    }
    return s;
}

void append(std::vector<uint8_t>* to, const uint8_t* data, size_t len) {
    to->insert(to->end(), data, data + len);
}

// How well this controller can serve a tag type: higher wins when one tag
// answers with several protocols.
int preference(phNfc_eRemDevType_t type) {
    switch (type) {
        case phNfc_eISO14443_A_PICC:
        case phNfc_eISO14443_4A_PICC:
        case phNfc_eISO14443_B_PICC:
        case phNfc_eISO14443_4B_PICC:
            return 5;
        case phNfc_eMifare_PICC:
        case phNfc_eISO14443_3A_PICC:
            return 4;
        case phNfc_eFelica_PICC:
            return 3;
        case phNfc_eISO15693_PICC:
            return 2;
        case phNfc_eJewel_PICC:
            return 1;
        default:
            return 0;
    }
}

}  // namespace

NciController::NciController() {
    mThread = std::thread([this] { run(); });
}

NciController::~NciController() {
    post([this] {
        stopRf();
        mChip.close();
    });
    {
        std::lock_guard<std::mutex> lock(mLock);
        mQuit = true;
    }
    mCond.notify_all();
    mThread.join();
}

void NciController::setSinks(DataSink data, EventSink events) {
    post([this, data, events] {
        mDataSink = data;
        mEventSink = events;
    });
}

void NciController::post(std::function<void()> task) {
    {
        std::lock_guard<std::mutex> lock(mLock);
        mTasks.push_back(std::move(task));
    }
    mCond.notify_all();
}

void NciController::run() {
    pthread_setname_np(pthread_self(), "nci");
    while (true) {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lock(mLock);
            mBusy = false;
            mCond.notify_all();
            mCond.wait(lock, [this] { return !mTasks.empty() || mQuit; });
            if (mTasks.empty()) return;
            task = std::move(mTasks.front());
            mTasks.pop_front();
            mBusy = true;
        }
        task();
    }
}

void NciController::flush() {
    std::unique_lock<std::mutex> lock(mLock);
    mCond.wait(lock, [this] { return mTasks.empty() && !mBusy; });
}

void NciController::open() {
    post([this] { doOpen(); });
}

void NciController::close() {
    post([this] { doClose(); });
}

void NciController::powerCycle() {
    post([this] { doOpen(); });
}

void NciController::coreInitialized() {
    post([this] {
        if (mEventSink) mEventSink(HalEvent::kPostInitDone, true);
    });
}

void NciController::preDiscover() {
    post([this] {
        if (mEventSink) mEventSink(HalEvent::kPreDiscoverDone, true);
    });
}

void NciController::write(std::vector<uint8_t> packet) {
    post([this, packet = std::move(packet)] { onPacket(packet); });
}

void NciController::doOpen() {
    stopRf();
    // An open without a close before it follows a stack that gave up on the
    // controller: start from a chip that was off.
    if (mChip.isOpen()) {
        ALOGW("open with the chip up: restarting it");
        mChip.close();
    }
    bool ok = mChip.open();
    if (ok) {
        // The settings are in the chip's EEPROM already unless the chip was
        // replaced or reset to its factory state.
        int written = mChip.applyBoardEeprom(false);
        if (written < 0) {
            ALOGE("could not check the EEPROM settings");
        } else if (written > 0) {
            ALOGW("%d EEPROM settings written", written);
        }
    }
    if (mEventSink) mEventSink(HalEvent::kOpenDone, ok);
}

void NciController::doClose() {
    stopRf();
    mChip.close();
    mConfig.clear();
    if (mEventSink) mEventSink(HalEvent::kCloseDone, true);
}

// Leaves the tag, if there is one, and switches the RF field off.
void NciController::stopRf() {
    mGeneration++;
    if (mChip.isOpen()) {
        if (mRf == Rf::kPollActive || mRf == Rf::kHostSelect) {
            mChip.disconnect(mTarget.handle, false);
        } else if (mRf == Rf::kDiscovery && mPolling) {
            mChip.stopPolling();
        }
    }
    mPolling = false;
    mRf = Rf::kIdle;
    mSegments.clear();
}

void NciController::send(const std::vector<uint8_t>& packet) {
    if (mVerbose) ALOGD("-> %s", hex(packet).c_str());
    if (mDataSink) mDataSink(packet);
}

void NciController::respond(uint8_t gid, uint8_t oid, const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> packet = {static_cast<uint8_t>(kMtResponse << 5 | gid), oid,
                                   static_cast<uint8_t>(payload.size())};
    packet.insert(packet.end(), payload.begin(), payload.end());
    send(packet);
}

void NciController::notify(uint8_t gid, uint8_t oid, const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> packet = {static_cast<uint8_t>(kMtNotification << 5 | gid), oid,
                                   static_cast<uint8_t>(payload.size())};
    packet.insert(packet.end(), payload.begin(), payload.end());
    send(packet);
}

// Data to the stack on the RF connection, in as many packets as it takes.
void NciController::sendData(const std::vector<uint8_t>& payload) {
    size_t offset = 0;
    do {
        size_t len = payload.size() - offset;
        bool more = len > kMaxPayload;
        if (more) len = kMaxPayload;
        std::vector<uint8_t> packet = {
                static_cast<uint8_t>(kMtData << 5 | (more ? 0x10 : 0x00) | kRfConnId), 0x00,
                static_cast<uint8_t>(len)};
        packet.insert(packet.end(), payload.begin() + offset, payload.begin() + offset + len);
        send(packet);
        offset += len;
    } while (offset < payload.size());
}

void NciController::onPacket(const std::vector<uint8_t>& packet) {
    if (mVerbose) ALOGD("<- %s", hex(packet).c_str());
    if (packet.size() < 3 || packet.size() < 3u + packet[2]) {
        ALOGE("short NCI packet dropped: %s", hex(packet).c_str());
        return;
    }
    uint8_t type = packet[0] >> 5;
    std::vector<uint8_t> payload(packet.begin() + 3, packet.begin() + 3 + packet[2]);

    if (type == kMtData) {
        bool more = (packet[0] & 0x10) != 0;
        // Every packet taken gives its credit back.
        notify(kGidCore, kCoreConnCredits, {0x01, kRfConnId, 0x01});
        mSegments.insert(mSegments.end(), payload.begin(), payload.end());
        if (more) return;
        std::vector<uint8_t> message;
        message.swap(mSegments);
        onData(message);
        return;
    }
    if (type != kMtCommand) {
        ALOGE("unexpected NCI message type %u dropped", type);
        return;
    }

    uint8_t gid = packet[0] & 0x0F;
    uint8_t oid = packet[1] & 0x3F;
    if (!mChip.isOpen()) {
        respond(gid, oid, {kStatusFailed});
        return;
    }
    switch (gid) {
        case kGidCore:
            onCoreCommand(oid, payload);
            break;
        case kGidRf:
            onRfCommand(oid, payload);
            break;
        case kGidNfcee:
            onNfceeCommand(oid, payload);
            break;
        case kGidProp:
            onPropCommand(oid, payload);
            break;
        default:
            respond(gid, oid, {kStatusUnknownGid});
            break;
    }
}

void NciController::onCoreCommand(uint8_t oid, const std::vector<uint8_t>& payload) {
    switch (oid) {
        case kCoreReset: {
            bool resetConfig = !payload.empty() && payload[0] == 0x01;
            stopRf();
            if (resetConfig) mConfig.clear();
            // Status, NCI version 1.0, configuration kept or reset.
            respond(kGidCore, oid,
                    {kStatusOk, 0x10, static_cast<uint8_t>(resetConfig ? 0x01 : 0x00)});
            break;
        }
        case kCoreInit: {
            Version version;
            mChip.getVersion(&version);
            respond(kGidCore, oid,
                    {
                            kStatusOk,
                            // Features: no discovery frequency setting, the
                            // host configures discovery alone, no routing by
                            // technology, protocol or AID, no power-off
                            // states.
                            0x00, 0x00, 0x00, 0x00,
                            // RF interfaces
                            0x02, kIntfFrame, kIntfIsoDep,
                            // Logical connections besides the RF one
                            0x00,
                            // Routing table size. There is no listen
                            // mode to route, but the stack takes a table
                            // without room as an error.
                            0x00, 0x01,
                            // Largest control packet payload
                            static_cast<uint8_t>(kMaxPayload),
                            // Largest "large parameter"
                            0xFF, 0x00,
                            // Manufacturer: NXP
                            0x04,
                            // Manufacturer's data: the firmware version
                            static_cast<uint8_t>(version.firmware >> 24),
                            static_cast<uint8_t>(version.firmware >> 16),
                            static_cast<uint8_t>(version.firmware >> 8),
                            static_cast<uint8_t>(version.firmware),
                    });
            break;
        }
        case kCoreSetConfig: {
            // Number of parameters, then for each: ID, length, value.
            size_t at = 1;
            bool ok = !payload.empty();
            for (unsigned i = 0; ok && i < payload[0]; i++) {
                if (at + 2 > payload.size() || at + 2 + payload[at + 1] > payload.size()) {
                    ok = false;
                    break;
                }
                uint8_t id = payload[at];
                uint8_t len = payload[at + 1];
                mConfig[id].assign(payload.begin() + at + 2, payload.begin() + at + 2 + len);
                at += 2 + len;
            }
            if (ok) {
                respond(kGidCore, oid, {kStatusOk, 0x00});
            } else {
                respond(kGidCore, oid, {kStatusSyntaxError, 0x00});
            }
            break;
        }
        case kCoreGetConfig: {
            std::vector<uint8_t> found;
            std::vector<uint8_t> unknown;
            uint8_t count = payload.empty() ? 0 : payload[0];
            for (unsigned i = 0; i < count && 1 + i < payload.size(); i++) {
                uint8_t id = payload[1 + i];
                auto it = mConfig.find(id);
                if (it != mConfig.end()) {
                    found.push_back(id);
                    found.push_back(static_cast<uint8_t>(it->second.size()));
                    found.insert(found.end(), it->second.begin(), it->second.end());
                } else if (id == kParamLfT3tMax) {
                    // No card emulation: no type 3 identifiers to listen for.
                    found.insert(found.end(), {id, 0x01, 0x00});
                } else {
                    unknown.insert(unknown.end(), {id, 0x00});
                }
            }
            std::vector<uint8_t> rsp;
            if (unknown.empty()) {
                rsp = {kStatusOk, count};
                rsp.insert(rsp.end(), found.begin(), found.end());
            } else {
                rsp = {kStatusInvalidParam, static_cast<uint8_t>(unknown.size() / 2)};
                rsp.insert(rsp.end(), unknown.begin(), unknown.end());
            }
            respond(kGidCore, oid, rsp);
            break;
        }
        case kCoreConnCreate:
            // Status, payload size, credits, connection ID.
            respond(kGidCore, oid, {kStatusRejected, 0x00, 0x00, 0x00});
            break;
        case kCoreConnClose:
            respond(kGidCore, oid, {kStatusRejected});
            break;
        default:
            respond(kGidCore, oid, {kStatusUnknownOid});
            break;
    }
}

void NciController::onNfceeCommand(uint8_t oid, const std::vector<uint8_t>& /*payload*/) {
    if (oid == kNfceeDiscover) {
        // Status and number of NFCEEs: none.
        respond(kGidNfcee, oid, {kStatusOk, 0x00});
    } else {
        respond(kGidNfcee, oid, {kStatusRejected});
    }
}

void NciController::onPropCommand(uint8_t oid, const std::vector<uint8_t>& payload) {
    if (oid != kPropAndroid) {
        respond(kGidProp, oid, {kStatusNotSupported});
        return;
    }
    // Android's own commands. The stack reads the sub-command, the status and
    // one more byte of the response without checking its length.
    uint8_t sub = payload.empty() ? 0xFF : payload[0];
    switch (sub) {
        case kAndroidGetCaps:
            // Status, version (2 bytes), number of capabilities: none.
            respond(kGidProp, oid, {sub, kStatusOk, 0x00, 0x00, 0x00});
            break;
        case kAndroidQueryPassiveObserve:
            // Status, observe mode: off.
            respond(kGidProp, oid, {sub, kStatusOk, 0x00});
            break;
        default:
            respond(kGidProp, oid, {sub, kStatusNotSupported, 0x00});
            break;
    }
}

void NciController::onRfCommand(uint8_t oid, const std::vector<uint8_t>& payload) {
    switch (oid) {
        case kRfDiscoverMap:
            // The mapping is fixed: ISO-DEP tags come with the ISO-DEP
            // interface (the chip runs that protocol itself), the others
            // with the Frame interface.
            respond(kGidRf, oid, {kStatusOk});
            break;
        case kRfSetRouting:
            respond(kGidRf, oid, {kStatusOk});
            break;
        case kRfGetRouting:
            respond(kGidRf, oid, {kStatusOk});
            // Last notification, no entries.
            notify(kGidRf, oid, {0x00, 0x00});
            break;
        case kRfDiscover:
            onDiscover(payload);
            break;
        case kRfDiscoverSelect:
            onSelect(payload);
            break;
        case kRfDeactivate:
            onDeactivate(payload);
            break;
        case kRfT3tPolling: {
            // SENSF_REQ parameters: system code (2), request code, time slots.
            if (mRf != Rf::kPollActive || mProtocol != kProtoT3t || payload.size() < 4) {
                respond(kGidRf, oid, {kStatusSemanticError});
                break;
            }
            respond(kGidRf, oid, {kStatusOk});
            const uint8_t poll[] = {0x06, 0x00, payload[0], payload[1], payload[2], payload[3]};
            phNfc_uCmdList_t cmd;
            memset(&cmd, 0, sizeof(cmd));
            cmd.FelCmd = phNfc_eFelica_Raw;
            std::vector<uint8_t> rx;
            Xfer x = mChip.transceive(mTarget.handle, cmd, 0, poll, sizeof(poll), &rx);
            if (x == Xfer::kOk && rx.size() >= 18 && rx[1] == 0x01) {
                // Status, number of responses, then length and SENSF_RES
                // without its length and response code bytes.
                std::vector<uint8_t> ntf = {kStatusOk, 0x01, static_cast<uint8_t>(rx.size() - 2)};
                ntf.insert(ntf.end(), rx.begin() + 2, rx.end());
                notify(kGidRf, oid, ntf);
            } else {
                notify(kGidRf, oid, {kStatusFailed, 0x00});
            }
            break;
        }
        case kRfParameterUpdate:
            // Status and number of parameters refused: all of them are fixed.
            respond(kGidRf, oid, {kStatusRejected, 0x00});
            break;
        case kRfIsoDepNakPresence: {
            if (mRf != Rf::kPollActive || mProtocol != kProtoIsoDep) {
                respond(kGidRf, oid, {kStatusSemanticError});
                break;
            }
            respond(kGidRf, oid, {kStatusOk});
            bool present = mChip.isPresent(mTarget.handle);
            notify(kGidRf, oid, {present ? kStatusOk : kStatusRfTimeout});
            break;
        }
        default:
            respond(kGidRf, oid, {kStatusUnknownOid});
            break;
    }
}

unsigned NciController::pollPeriodMs() const {
    // TOTAL_DURATION: the length of one discovery period in ms, low byte first.
    auto it = mConfig.find(kParamTotalDuration);
    if (it == mConfig.end() || it->second.size() < 2) return 300;
    return it->second[0] | it->second[1] << 8;
}

void NciController::onDiscover(const std::vector<uint8_t>& payload) {
    if (mRf != Rf::kIdle) {
        respond(kGidRf, kRfDiscover, {kStatusSemanticError});
        return;
    }
    // Number of configurations, then for each: technology and mode, frequency.
    unsigned mask = 0;
    uint8_t count = payload.empty() ? 0 : payload[0];
    for (unsigned i = 0; i < count && 1 + i * 2 < payload.size(); i++) {
        switch (payload[1 + i * 2]) {
            case kModePollA:
                mask |= kPollA;
                break;
            case kModePollB:
                mask |= kPollB;
                break;
            case kModePollF:
                mask |= kPollF;
                break;
            case kModePollV:
                mask |= kPollV;
                break;
            default:
                // Listen modes and active modes: not served.
                break;
        }
    }

    mGeneration++;
    mPolling = false;
    mPollMask = mask;
    if (mask != 0) {
        if (!startChipPolling()) {
            ALOGE("the polling loop did not start");
            respond(kGidRf, kRfDiscover, {kStatusFailed});
            return;
        }
        mPolling = true;
    }
    mRf = Rf::kDiscovery;
    respond(kGidRf, kRfDiscover, {kStatusOk});
}

// Starts the chip's polling loop for mPollMask. What it finds comes back on
// the work thread, marked with the discovery it belongs to.
bool NciController::startChipPolling() {
    unsigned generation = mGeneration;
    return mChip.startPolling(
            mPollMask, pollPeriodMs(),
            [this, generation](const std::vector<Target>& targets, bool /*multiple*/) {
                post([this, generation, targets] { onFound(generation, targets); });
            });
}

// For when the chip did not go back to polling by itself.
void NciController::restartChipPolling() {
    ALOGW("restarting the polling loop");
    mChip.stopPolling();
    if (!startChipPolling()) ALOGE("the polling loop did not start again");
}

// Works out how a tag is presented to the stack. False for a tag type this
// controller cannot serve.
bool NciController::classify(const Target& target) {
    uint8_t protocol;
    switch (target.info.RemDevType) {
        case phNfc_eISO14443_A_PICC:
        case phNfc_eISO14443_4A_PICC:
            mMode = kModePollA;
            protocol = kProtoIsoDep;
            break;
        case phNfc_eISO14443_B_PICC:
        case phNfc_eISO14443_4B_PICC:
            mMode = kModePollB;
            protocol = kProtoIsoDep;
            break;
        case phNfc_eMifare_PICC:
        case phNfc_eISO14443_3A_PICC:
            // MIFARE Classic comes through here too: the stack then sees an
            // ISO 14443-3 A tag with the Classic's SAK.
            mMode = kModePollA;
            protocol = kProtoT2t;
            break;
        case phNfc_eJewel_PICC:
            mMode = kModePollA;
            protocol = kProtoT1t;
            break;
        case phNfc_eFelica_PICC:
            mMode = kModePollF;
            protocol = kProtoT3t;
            break;
        case phNfc_eISO15693_PICC:
            mMode = kModePollV;
            protocol = kProto15693;
            break;
        default:
            return false;
    }
    mProtocol = protocol;
    mInterface = protocol == kProtoIsoDep ? kIntfIsoDep : kIntfFrame;
    return true;
}

void NciController::onFound(unsigned generation, const std::vector<Target>& targets) {
    if (generation != mGeneration || mRf != Rf::kDiscovery || targets.empty()) return;

    const Target* best = &targets[0];
    for (const Target& t : targets) {
        if (preference(t.info.RemDevType) > preference(best->info.RemDevType)) best = &t;
    }
    Target target = *best;
    if (!classify(target) || !mChip.connect(target.handle, &target.info)) {
        ALOGI("tag of type %d not taken", target.info.RemDevType);
        if (!mChip.resumePolling()) restartChipPolling();
        return;
    }
    if (mProtocol == kProtoIsoDep) mChip.setIsoTimeout(kTimeoutIsoDep);
    mTarget = target;
    mSegments.clear();
    mRf = Rf::kPollActive;
    sendActivated();
}

// RF_INTF_ACTIVATED_NTF for the tag in mTarget.
void NciController::sendActivated() {
    const phNfc_uRemoteDevInfo_t& info = mTarget.info.RemoteDevInfo;
    std::vector<uint8_t> tech;        // RF technology specific parameters
    std::vector<uint8_t> activation;  // activation parameters
    uint8_t bitRate = 0x00;           // 106 kbit/s

    switch (mMode) {
        case kModePollA: {
            const phNfc_sIso14443AInfo_t& a = info.Iso14443A_Info;
            if (mProtocol == kProtoT1t) {
                // SENS_RES of a type 1 tag, no NFCID1, no SEL_RES. The header
                // ROM bytes are the activation parameters.
                tech = {0x00, 0x0C, 0x00, 0x00};
                activation = {info.Jewel_Info.HeaderRom0, info.Jewel_Info.HeaderRom1};
                break;
            }
            // SENS_RES, NFCID1 length, NFCID1, SEL_RES length, SEL_RES.
            uint8_t uidLength = a.UidLength > PHHAL_MAX_UID_LENGTH ? PHHAL_MAX_UID_LENGTH
                                                                   : a.UidLength;
            tech = {a.AtqA[0], a.AtqA[1], uidLength};
            append(&tech, a.Uid, uidLength);
            tech.push_back(0x01);
            tech.push_back(a.Sak);
            if (mProtocol == kProtoIsoDep) {
                // The answer to RATS from its format byte on. The chip keeps
                // the interface bytes to itself, so they are put together
                // again here: frame size 256, TA, TB and TC present.
                uint8_t historical = a.AppDataLength > PHHAL_MAX_ATR_LENGTH ? PHHAL_MAX_ATR_LENGTH
                                                                           : a.AppDataLength;
                std::vector<uint8_t> ats = {0x78, a.MaxDataRate, a.Fwi_Sfgt, 0x02};
                append(&ats, a.AppData, historical);
                activation.push_back(static_cast<uint8_t>(ats.size()));
                activation.insert(activation.end(), ats.begin(), ats.end());
            }
            break;
        }
        case kModePollB: {
            const phNfc_sIso14443BInfo_t& b = info.Iso14443B_Info;
            // SENSB_RES length, SENSB_RES from its second byte on.
            tech.push_back(PHHAL_ATQB_LENGTH);
            append(&tech, b.AtqB.AtqRes, PHHAL_ATQB_LENGTH);
            {
                // The answer to ATTRIB: its first byte, then the higher
                // layer response.
                uint8_t higher = b.HiLayerRespLength > PHHAL_MAX_ATR_LENGTH ? PHHAL_MAX_ATR_LENGTH
                                                                           : b.HiLayerRespLength;
                activation.push_back(static_cast<uint8_t>(1 + higher));
                activation.push_back(0x00);
                append(&activation, b.HiLayerResp, higher);
            }
            break;
        }
        case kModePollF: {
            const phNfc_sFelicaInfo_t& f = info.Felica_Info;
            // Bit rate, SENSF_RES length, SENSF_RES: NFCID2, pad bytes,
            // system code.
            bitRate = 0x01;  // 212 kbit/s
            tech = {bitRate, PHHAL_FEL_ID_LEN + PHHAL_FEL_PM_LEN + PHHAL_FEL_SYS_CODE_LEN};
            append(&tech, f.IDm, PHHAL_FEL_ID_LEN);
            append(&tech, f.PMm, PHHAL_FEL_PM_LEN);
            append(&tech, f.SystemCode, PHHAL_FEL_SYS_CODE_LEN);
            break;
        }
        case kModePollV: {
            const phNfc_sIso15693Info_t& v = info.Iso15693_Info;
            // Response flags, DSFID, UID.
            tech = {v.Flags, v.Dsfid};
            append(&tech, v.Uid, PHHAL_15693_UID_LENGTH);
            break;
        }
    }

    std::vector<uint8_t> ntf = {
            kRfDiscoveryId,
            mInterface,
            mProtocol,
            mMode,
            // Largest data packet payload, credits to start with
            static_cast<uint8_t>(kMaxPayload),
            0x01,
            static_cast<uint8_t>(tech.size()),
    };
    ntf.insert(ntf.end(), tech.begin(), tech.end());
    // Technology and mode of the data exchange, bit rates both ways
    ntf.insert(ntf.end(), {mMode, bitRate, bitRate});
    ntf.push_back(static_cast<uint8_t>(activation.size()));
    ntf.insert(ntf.end(), activation.begin(), activation.end());
    notify(kGidRf, kRfIntfActivated, ntf);
}

void NciController::onSelect(const std::vector<uint8_t>& payload) {
    // Discovery ID, protocol, interface.
    if (mRf != Rf::kHostSelect || payload.size() < 3 || payload[0] != kRfDiscoveryId) {
        respond(kGidRf, kRfDiscoverSelect, {kStatusSemanticError});
        return;
    }
    // Only the interface the tag came with: raw frames for an ISO-DEP tag
    // are more than the chip can do.
    if (payload[1] != mProtocol || payload[2] != mInterface) {
        respond(kGidRf, kRfDiscoverSelect, {kStatusRejected});
        return;
    }
    respond(kGidRf, kRfDiscoverSelect, {kStatusOk});

    // Waking the tag up again. Type 1 and ISO 15693 tags have no sleep state
    // to come back from.
    bool awake = mProtocol == kProtoT1t || mProtocol == kProto15693 ||
                 mChip.reconnect(mTarget.handle);
    if (!awake) {
        notify(kGidCore, kCoreGenericError, {kStatusActivationFailed});
        return;
    }
    if (mProtocol == kProtoIsoDep) mChip.setIsoTimeout(kTimeoutIsoDep);
    mSegments.clear();
    mRf = Rf::kPollActive;
    sendActivated();
}

void NciController::onDeactivate(const std::vector<uint8_t>& payload) {
    uint8_t type = payload.empty() ? kDeactIdle : payload[0];
    switch (mRf) {
        case Rf::kIdle:
            respond(kGidRf, kRfDeactivate, {kStatusOk});
            break;
        case Rf::kDiscovery:
        case Rf::kHostSelect:
            // To idle whatever was asked for, and without a notification.
            stopRf();
            respond(kGidRf, kRfDeactivate, {kStatusOk});
            break;
        case Rf::kPollActive:
            mSegments.clear();
            if (type == kDeactSleep || type == kDeactSleepAf) {
                // The tag stays as it is until the stack selects it again or
                // lets it go.
                mRf = Rf::kHostSelect;
            } else if (type == kDeactDiscovery) {
                if (!mChip.disconnect(mTarget.handle, true)) restartChipPolling();
                mRf = Rf::kDiscovery;
            } else {
                type = kDeactIdle;
                stopRf();
            }
            respond(kGidRf, kRfDeactivate, {kStatusOk});
            notify(kGidRf, kRfDeactivate, {type, kDeactReasonDhRequest});
            break;
    }
}

// Data from the stack for the tag.
void NciController::onData(const std::vector<uint8_t>& payload) {
    if (mRf != Rf::kPollActive) {
        ALOGW("data without an active tag dropped");
        return;
    }

    phNfc_uCmdList_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    std::vector<uint8_t> tx = payload;
    std::vector<uint8_t> rx;
    Xfer x = Xfer::kError;

    if (mProtocol == kProtoIsoDep) {
        if (payload.empty()) {
            // An empty I-block: the stack's presence check.
            x = mChip.isPresent(mTarget.handle) ? Xfer::kOk : Xfer::kTimeout;
        } else {
            cmd.Iso144434Cmd = phNfc_eIso14443_4_Raw;
            x = mChip.transceive(mTarget.handle, cmd, 0, tx.data(), tx.size(), &rx);
        }
        if (x == Xfer::kOk) {
            sendData(rx);
            return;
        }
    } else if (mProtocol == kProtoT2t && !payload.empty()) {
        // A frame for an ISO 14443-3 A tag. The stack sends it without the
        // CRC and wants the answer without it, followed by a status byte.
        tx.resize(payload.size() + 2);
        appendCrcA(tx.data(), payload.size());
        cmd.MfCmd = phNfc_eMifareRaw;
        mChip.setRawTimeout(payload[0] == kT2tRead ? kTimeoutT2tRead : kTimeoutT2tOther);
        x = mChip.transceive(mTarget.handle, cmd, 0, tx.data(), tx.size(), &rx);
        if (x == Xfer::kOk) {
            uint8_t status = kStatusOk;
            if (rx.size() > 2) {
                if (!hasCrcA(rx.data(), rx.size())) status = kStatusRfFrameCorrupted;
                rx.resize(rx.size() - 2);
            } else if (payload[0] == kT2tWrite) {
                // The chip does not hand out the 4 bits of an ACK, so
                // libnfc-nxp sends a WRITE as the chip's own write command
                // and reports its success without data.
                rx = {kT2tAck};
            }
            // Any other short answer is the 4 bits of an ACK or a NAK.
            rx.push_back(status);
            sendData(rx);
            return;
        }
    } else if (mProtocol == kProtoT1t && !payload.empty()) {
        cmd.JewelCmd = phNfc_eJewel_Raw;
        x = mChip.transceive(mTarget.handle, cmd, 0, tx.data(), tx.size(), &rx);
        if (x == Xfer::kOk) {
            rx.push_back(kStatusOk);
            sendData(rx);
            return;
        }
    } else if (mProtocol == kProtoT3t && !payload.empty()) {
        cmd.FelCmd = phNfc_eFelica_Raw;
        x = mChip.transceive(mTarget.handle, cmd, 0, tx.data(), tx.size(), &rx);
        if (x == Xfer::kOk) {
            rx.push_back(kStatusOk);
            sendData(rx);
            return;
        }
    } else if (mProtocol == kProto15693 && !payload.empty()) {
        cmd.Iso15693Cmd = phNfc_eIso15693_Cmd;
        x = mChip.transceive(mTarget.handle, cmd, 0, tx.data(), tx.size(), &rx);
        if (x == Xfer::kOk) {
            sendData(rx);
            return;
        }
    }
    uint8_t status = (x == Xfer::kTimeout || x == Xfer::kLost) ? kStatusRfTimeout
                                                               : kStatusRfTransmissionError;
    notify(kGidCore, kCoreInterfaceError, {status, kRfConnId});
}

}  // namespace pn544
