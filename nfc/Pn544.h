/*
 * Copyright (C) 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include <functional>
#include <vector>

extern "C" {
#include <phNfcStatus.h>
#include <phNfcTypes.h>
#include <phLibNfc.h>
#include <phLibNfcStatus.h>
}

namespace pn544 {

// One tag (or one protocol of a tag) as the library reported it.
struct Target {
    phLibNfc_Handle handle = 0;
    phLibNfc_sRemoteDevInformation_t info = {};
};

struct Version {
    uint32_t firmware = 0;
    uint32_t hardware = 0;
    uint8_t model = 0;
    uint8_t hci = 0;
    uint8_t full[NXP_FULL_VERSION_LEN] = {};
};

// What to poll for.
enum : unsigned {
    kPollA = 1u << 0,
    kPollB = 1u << 1,
    kPollF = 1u << 2,
    kPollV = 1u << 3,
};

// Result of an exchange with a tag.
enum class Xfer {
    kOk,
    kTimeout,   // no answer from the tag
    kLost,      // the tag is gone
    kError,     // anything else
};

// CRC of ISO 14443 A frames (CRC_A).
inline uint16_t crcA(const uint8_t* data, size_t len) {
    uint16_t crc = 0x6363;
    for (size_t i = 0; i < len; i++) {
        uint8_t b = data[i] ^ static_cast<uint8_t>(crc & 0xFF);
        b ^= static_cast<uint8_t>(b << 4);
        crc = static_cast<uint16_t>((crc >> 8) ^ (b << 8) ^ (b << 3) ^ (b >> 4));
    }
    return crc;
}

// Writes the CRC of the len bytes at data behind them (two more bytes).
inline void appendCrcA(uint8_t* data, size_t len) {
    uint16_t crc = crcA(data, len);
    data[len] = static_cast<uint8_t>(crc & 0xFF);
    data[len + 1] = static_cast<uint8_t>(crc >> 8);
}

// True when the last two of the len bytes are the CRC of those before them.
inline bool hasCrcA(const uint8_t* data, size_t len) {
    if (len < 3) return false;
    uint16_t crc = crcA(data, len - 2);
    return data[len - 2] == (crc & 0xFF) && data[len - 1] == (crc >> 8);
}

// Blocking interface to libnfc-nxp, the stack that drives the PN544 over
// /dev/pn544. Every call waits for the library's callback. The calls may come
// from any thread, one at a time.
class Chip {
  public:
    // Called on the library's own thread when tags are found. It must not
    // call back into Chip.
    using FoundCallback =
            std::function<void(const std::vector<Target>& targets, bool multipleProtocols)>;

    // Powers the chip up and brings the link up.
    bool open();
    // Shuts the link down and powers the chip off.
    void close();
    bool isOpen() const { return mOpen; }

    bool getVersion(Version* version);

    bool eepromRead(uint16_t address, uint8_t* value);
    bool eepromWrite(uint16_t address, uint8_t value);
    // Writes the board's EEPROM settings where the chip holds another value.
    // Returns the number of entries written, or -1 on failure. With dryRun
    // nothing is written and the number of differing entries is returned.
    int applyBoardEeprom(bool dryRun);

    // Starts the polling loop for the given technologies (kPoll*), with one
    // poll every periodMs. The loop stops when a tag is found: connect() and
    // disconnect(), or resumePolling(), take it from there.
    bool startPolling(unsigned techMask, unsigned periodMs, FoundCallback found);
    // Continues the polling loop after a tag that was found but not kept.
    bool resumePolling();
    // Switches the RF field off.
    bool stopPolling();

    bool connect(phLibNfc_Handle handle, phLibNfc_sRemoteDevInformation_t* info);
    bool reconnect(phLibNfc_Handle handle);
    // Leaves the tag. With restartPolling the polling loop continues.
    bool disconnect(phLibNfc_Handle handle, bool restartPolling);
    bool isPresent(phLibNfc_Handle handle);

    // Sends tx to the connected tag and waits for the answer. cmd and addr
    // are those of phLibNfc_sTransceiveInfo_t.
    Xfer transceive(phLibNfc_Handle handle, phNfc_uCmdList_t cmd, uint8_t addr,
                    const uint8_t* tx, size_t txLen, std::vector<uint8_t>* rx);

    // Exchange timeouts back to the library's defaults.
    void resetTimeouts();
    // Time to wait for the answer to a raw ISO 14443-3 A frame:
    // 302 us * 2^exponent (the default 11 gives 618 ms).
    void setRawTimeout(uint8_t exponent);
    // The same for an exchange with an ISO-DEP tag (the default is 11 too).
    void setIsoTimeout(uint8_t exponent);

  private:
    bool configureDiscovery(unsigned techMask, bool resume);
    bool secureElementsOff();

    bool mOpen = false;
    bool mDriverUp = false;
    void* mHwRef = nullptr;
    unsigned mTechMask = 0;
    unsigned mPeriodMs = 300;
    FoundCallback mFound;
};

}  // namespace pn544
