/*
 * Copyright (C) 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 *
 * Bench tool for the NFC chip of the Lumia 930, without Android's NFC stack:
 *
 *   pn544_test chip [seconds] [--write-eeprom]
 *       Brings the PN544 up, prints its version, compares its EEPROM with
 *       the board's settings and polls for tags for the given time.
 *
 *   pn544_test nci [seconds]
 *       Plays the part of Android's stack: sends the NCI commands of a start
 *       to the software NCI controller, waits for a tag, reads from it,
 *       checks its presence, puts it to sleep and wakes it up.
 *
 * Stop the NFC service before running it: only one user of /dev/pn544 works.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>

#include "NciController.h"
#include "Pn544.h"
#include "pn544_board.h"

using pn544::Chip;
using pn544::HalEvent;
using pn544::NciController;
using pn544::Target;
using pn544::Xfer;

namespace {

std::string hex(const uint8_t* data, size_t len) {
    std::string s;
    char b[4];
    for (size_t i = 0; i < len; i++) {
        snprintf(b, sizeof(b), "%02X", data[i]);
        s += b;
    }
    return s;
}

const char* typeName(phNfc_eRemDevType_t type) {
    switch (type) {
        case phNfc_eISO14443_A_PICC: return "ISO 14443 A";
        case phNfc_eISO14443_4A_PICC: return "ISO 14443-4 A";
        case phNfc_eISO14443_3A_PICC: return "ISO 14443-3 A";
        case phNfc_eMifare_PICC: return "MIFARE";
        case phNfc_eISO14443_B_PICC: return "ISO 14443 B";
        case phNfc_eISO14443_4B_PICC: return "ISO 14443-4 B";
        case phNfc_eFelica_PICC: return "FeliCa";
        case phNfc_eJewel_PICC: return "Jewel";
        case phNfc_eISO15693_PICC: return "ISO 15693";
        case phNfc_eNfcIP1_Target: return "NFC-IP1 target";
        case phNfc_eNfcIP1_Initiator: return "NFC-IP1 initiator";
        default: return "unknown";
    }
}

void describe(const Target& t) {
    const auto& i = t.info.RemoteDevInfo;
    printf("  handle 0x%lx: %s", static_cast<unsigned long>(t.handle),
           typeName(t.info.RemDevType));
    switch (t.info.RemDevType) {
        case phNfc_eISO14443_A_PICC:
        case phNfc_eISO14443_4A_PICC:
        case phNfc_eISO14443_3A_PICC:
        case phNfc_eMifare_PICC:
            printf(", UID %s, SAK %02X, ATQA %02X%02X, ATS data %s\n",
                   hex(i.Iso14443A_Info.Uid, i.Iso14443A_Info.UidLength).c_str(),
                   i.Iso14443A_Info.Sak, i.Iso14443A_Info.AtqA[0], i.Iso14443A_Info.AtqA[1],
                   hex(i.Iso14443A_Info.AppData, i.Iso14443A_Info.AppDataLength).c_str());
            break;
        case phNfc_eISO14443_B_PICC:
        case phNfc_eISO14443_4B_PICC:
            printf(", ATQB %s\n", hex(i.Iso14443B_Info.AtqB.AtqRes, PHHAL_ATQB_LENGTH).c_str());
            break;
        case phNfc_eFelica_PICC:
            printf(", IDm %s, PMm %s\n", hex(i.Felica_Info.IDm, i.Felica_Info.IDmLength).c_str(),
                   hex(i.Felica_Info.PMm, PHHAL_FEL_PM_LEN).c_str());
            break;
        case phNfc_eJewel_PICC:
            printf(", UID %s, header %02X %02X\n",
                   hex(i.Jewel_Info.Uid, i.Jewel_Info.UidLength).c_str(), i.Jewel_Info.HeaderRom0,
                   i.Jewel_Info.HeaderRom1);
            break;
        case phNfc_eISO15693_PICC:
            printf(", UID %s, DSFID %02X\n",
                   hex(i.Iso15693_Info.Uid, i.Iso15693_Info.UidLength).c_str(),
                   i.Iso15693_Info.Dsfid);
            break;
        default:
            printf("\n");
            break;
    }
}

const char* xferName(Xfer x) {
    switch (x) {
        case Xfer::kOk: return "ok";
        case Xfer::kTimeout: return "timeout";
        case Xfer::kLost: return "tag lost";
        default: return "error";
    }
}

struct Found {
    std::vector<Target> targets;
    bool multipleProtocols;
};

std::mutex gLock;
std::condition_variable gCond;
std::deque<Found> gFound;

void tryRead(Chip& chip, const Target& t) {
    std::vector<uint8_t> rx;
    phNfc_uCmdList_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    switch (t.info.RemDevType) {
        case phNfc_eMifare_PICC:
        case phNfc_eISO14443_3A_PICC: {
            // READ of page 0 as a raw frame, with the CRC added here.
            uint8_t frame[4] = {0x30, 0x00, 0, 0};
            pn544::appendCrcA(frame, 2);
            cmd.MfCmd = phNfc_eMifareRaw;
            Xfer x = chip.transceive(t.handle, cmd, 0, frame, sizeof(frame), &rx);
            printf("  READ page 0 (raw): %s %s\n", xferName(x), hex(rx.data(), rx.size()).c_str());
            break;
        }
        case phNfc_eISO14443_4A_PICC:
        case phNfc_eISO14443_4B_PICC: {
            // SELECT of the NDEF application.
            static const uint8_t apdu[] = {0x00, 0xA4, 0x04, 0x00, 0x07, 0xD2, 0x76,
                                           0x00, 0x00, 0x85, 0x01, 0x01, 0x00};
            cmd.Iso144434Cmd = phNfc_eIso14443_4_Raw;
            Xfer x = chip.transceive(t.handle, cmd, 0, apdu, sizeof(apdu), &rx);
            printf("  SELECT NDEF application: %s %s\n", xferName(x),
                   hex(rx.data(), rx.size()).c_str());
            break;
        }
        default:
            break;
    }
}

int chipTest(int seconds, bool writeEeprom) {
    Chip chip;
    printf("bringing the PN544 up\n");
    if (!chip.open()) {
        printf("FAILED: the chip did not come up (see logcat, tag nfc-pn544)\n");
        return 1;
    }

    pn544::Version v;
    if (chip.getVersion(&v)) {
        printf("firmware 0x%08x, hardware 0x%08x, model %u, HCI %u, full version %s\n", v.firmware,
               v.hardware, v.model, v.hci, hex(v.full, sizeof(v.full)).c_str());
    }

    size_t count = 0;
    const uint8_t* table = pn544_board_eeprom(&count);
    int different = 0;
    for (size_t i = 0; i < count; i++) {
        const uint8_t* e = table + i * 4;
        uint16_t address = static_cast<uint16_t>(e[1] << 8 | e[2]);
        uint8_t value = 0;
        if (!chip.eepromRead(address, &value)) {
            printf("EEPROM 0x%04X: read FAILED\n", address);
            continue;
        }
        if (value != e[3]) different++;
        printf("EEPROM 0x%04X: chip %02X, board %02X%s\n", address, value, e[3],
               value == e[3] ? "" : "  <- differs");
    }
    if (different != 0 && writeEeprom) {
        printf("writing %d EEPROM values: result %d\n", different, chip.applyBoardEeprom(false));
    }

    printf("polling for %d s: hold a tag to the back of the phone\n", seconds);
    bool polling = chip.startPolling(
            pn544::kPollA | pn544::kPollB | pn544::kPollF | pn544::kPollV, 300,
            [](const std::vector<Target>& targets, bool multipleProtocols) {
                std::lock_guard<std::mutex> lock(gLock);
                gFound.push_back({targets, multipleProtocols});
                gCond.notify_all();
            });
    if (!polling) {
        printf("FAILED: the polling loop did not start\n");
        chip.close();
        return 1;
    }

    int seen = 0;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    while (true) {
        Found found;
        {
            std::unique_lock<std::mutex> lock(gLock);
            if (!gCond.wait_until(lock, deadline, [] { return !gFound.empty(); })) break;
            found = gFound.front();
            gFound.pop_front();
        }
        seen++;
        printf("found %zu target(s)%s\n", found.targets.size(),
               found.multipleProtocols ? ", one tag with several protocols" : "");
        for (const Target& t : found.targets) describe(t);

        Target t = found.targets[0];
        if (!chip.connect(t.handle, &t.info)) {
            printf("  connect FAILED\n");
        } else {
            printf("  connected\n");
            tryRead(chip, t);
            int present = 0;
            while (chip.isPresent(t.handle) && std::chrono::steady_clock::now() < deadline) {
                present++;
                usleep(250000);
            }
            printf("  tag left after %d presence checks\n", present);
        }
        printf("  disconnect: %s\n", chip.disconnect(t.handle, true) ? "ok" : "FAILED");
    }

    printf("%d tag event(s). stopping\n", seen);
    printf("stop polling: %s\n", chip.stopPolling() ? "ok" : "FAILED");
    chip.close();
    printf("chip off\n");
    return 0;
}

// The stack's side of the NCI test: what the controller sent, in order.
class Stack {
  public:
    explicit Stack(NciController* controller) : mController(controller) {
        controller->setSinks(
                [this](const std::vector<uint8_t>& packet) {
                    std::lock_guard<std::mutex> lock(mLock);
                    mPackets.push_back(packet);
                    mCond.notify_all();
                },
                [this](HalEvent event, bool ok) {
                    std::lock_guard<std::mutex> lock(mLock);
                    mEvents.push_back({event, ok});
                    mCond.notify_all();
                });
    }

    void send(const std::vector<uint8_t>& packet) {
        printf("  >> %s\n", hex(packet.data(), packet.size()).c_str());
        mController->write(packet);
    }

    // Waits for a packet that starts with the given bytes. The packets before
    // it are printed and dropped.
    bool waitFor(const std::vector<uint8_t>& start, int timeoutMs, std::vector<uint8_t>* packet) {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        std::unique_lock<std::mutex> lock(mLock);
        while (true) {
            while (!mPackets.empty()) {
                std::vector<uint8_t> p = mPackets.front();
                mPackets.pop_front();
                printf("  << %s\n", hex(p.data(), p.size()).c_str());
                if (p.size() >= start.size() && memcmp(p.data(), start.data(), start.size()) == 0) {
                    if (packet != nullptr) *packet = p;
                    return true;
                }
            }
            if (mCond.wait_until(lock, deadline) == std::cv_status::timeout && mPackets.empty()) {
                return false;
            }
        }
    }

    bool waitEvent(HalEvent event, int timeoutMs) {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        std::unique_lock<std::mutex> lock(mLock);
        while (true) {
            while (!mEvents.empty()) {
                auto e = mEvents.front();
                mEvents.pop_front();
                if (e.first == event) return e.second;
            }
            if (mCond.wait_until(lock, deadline) == std::cv_status::timeout && mEvents.empty()) {
                return false;
            }
        }
    }

    // Sends a command and checks that the answer starts as expected.
    bool command(const char* what, const std::vector<uint8_t>& cmd,
                 const std::vector<uint8_t>& answer) {
        send(cmd);
        bool ok = waitFor(answer, 5000, nullptr);
        printf("%s: %s\n", what, ok ? "ok" : "FAILED");
        if (!ok) mFailures++;
        return ok;
    }

    // Sends data to the tag and waits for the tag's answer.
    bool exchange(const std::vector<uint8_t>& data, std::vector<uint8_t>* answer) {
        std::vector<uint8_t> packet = {0x00, 0x00, static_cast<uint8_t>(data.size())};
        packet.insert(packet.end(), data.begin(), data.end());
        send(packet);
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(5000);
        std::unique_lock<std::mutex> lock(mLock);
        while (true) {
            while (!mPackets.empty()) {
                std::vector<uint8_t> p = mPackets.front();
                mPackets.pop_front();
                printf("  << %s\n", hex(p.data(), p.size()).c_str());
                // A data packet, or an error on the RF interface.
                if (p.size() >= 3 && (p[0] & 0xE0) == 0x00) {
                    answer->assign(p.begin() + 3, p.end());
                    return true;
                }
                if (p.size() >= 2 && p[0] == 0x60 && p[1] == 0x08) return false;
            }
            if (mCond.wait_until(lock, deadline) == std::cv_status::timeout && mPackets.empty()) {
                return false;
            }
        }
    }

    void fail() { mFailures++; }
    int failures() const { return mFailures; }

  private:
    NciController* mController;
    std::mutex mLock;
    std::condition_variable mCond;
    std::deque<std::vector<uint8_t>> mPackets;
    std::deque<std::pair<HalEvent, bool>> mEvents;
    int mFailures = 0;
};

// One exchange that tells whether the tag is still there.
bool tagAnswers(Stack& stack, uint8_t protocol) {
    std::vector<uint8_t> answer;
    switch (protocol) {
        case 0x02:  // type 2: READ of page 0
            return stack.exchange({0x30, 0x00}, &answer) && answer.size() == 17 &&
                   answer.back() == 0x00;
        case 0x04:  // ISO-DEP: an empty I-block
            return stack.exchange({}, &answer);
        default:
            return false;
    }
}

int nciTest(int seconds) {
    NciController controller;
    Stack stack(&controller);

    printf("open\n");
    controller.open();
    if (!stack.waitEvent(HalEvent::kOpenDone, 30000)) {
        printf("FAILED: the chip did not come up (see logcat, tag nfc-pn544)\n");
        return 1;
    }

    stack.command("CORE_RESET", {0x20, 0x00, 0x01, 0x01}, {0x40, 0x00, 0x03, 0x00, 0x10, 0x01});
    stack.command("CORE_INIT", {0x20, 0x01, 0x00}, {0x40, 0x01, 0x13, 0x00});
    controller.coreInitialized();
    if (!stack.waitEvent(HalEvent::kPostInitDone, 5000)) {
        printf("no POST_INIT_CPLT: FAILED\n");
        stack.fail();
    }
    stack.command("RF_DISCOVER_MAP", {0x21, 0x00, 0x04, 0x01, 0x04, 0x03, 0x02},
                  {0x41, 0x00, 0x01, 0x00});
    stack.command("NFCEE_DISCOVER", {0x22, 0x00, 0x01, 0x01}, {0x42, 0x00, 0x02, 0x00, 0x00});
    stack.command("CORE_SET_CONFIG (500 ms period)",
                  {0x20, 0x02, 0x05, 0x01, 0x00, 0x02, 0xF4, 0x01}, {0x40, 0x02, 0x02, 0x00, 0x00});
    stack.command("CORE_GET_CONFIG (period)", {0x20, 0x03, 0x02, 0x01, 0x00},
                  {0x40, 0x03, 0x06, 0x00, 0x01, 0x00, 0x02, 0xF4, 0x01});
    stack.command("CORE_GET_CONFIG (LF_T3T_MAX)", {0x20, 0x03, 0x02, 0x01, 0x52},
                  {0x40, 0x03, 0x05, 0x00, 0x01, 0x52, 0x01, 0x00});
    stack.command("CORE_GET_CONFIG (unknown)", {0x20, 0x03, 0x02, 0x01, 0x21},
                  {0x40, 0x03, 0x04, 0x09, 0x01, 0x21, 0x00});
    stack.command("Android GET_CAPS", {0x2F, 0x0C, 0x01, 0x00},
                  {0x4F, 0x0C, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00});
    stack.command("Android observe mode query", {0x2F, 0x0C, 0x01, 0x04},
                  {0x4F, 0x0C, 0x03, 0x04, 0x00, 0x00});
    stack.command("unknown command", {0x21, 0x3F, 0x00}, {0x41, 0x3F, 0x01, 0x08});
    stack.command("RF_SET_LISTEN_MODE_ROUTING", {0x21, 0x01, 0x07, 0x00, 0x01, 0x01, 0x03, 0x00,
                                                 0x01, 0x04},
                  {0x41, 0x01, 0x01, 0x00});

    controller.preDiscover();
    if (!stack.waitEvent(HalEvent::kPreDiscoverDone, 5000)) {
        printf("no PRE_DISCOVER_CPLT: FAILED\n");
        stack.fail();
    }
    // Poll A, B, F and ISO 15693, listen A (which the controller leaves out).
    stack.command("RF_DISCOVER", {0x21, 0x03, 0x0B, 0x05, 0x00, 0x01, 0x01, 0x01, 0x02, 0x01,
                                  0x06, 0x01, 0x80, 0x01},
                  {0x41, 0x03, 0x01, 0x00});

    printf("polling for %d s: hold a tag to the back of the phone\n", seconds);
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    int tags = 0;
    while (true) {
        auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - std::chrono::steady_clock::now());
        if (left.count() <= 0) break;
        std::vector<uint8_t> activated;
        if (!stack.waitFor({0x61, 0x05}, static_cast<int>(left.count()), &activated)) break;
        tags++;
        if (activated.size() < 7) {
            printf("short activation notice: FAILED\n");
            stack.fail();
            break;
        }
        uint8_t interface = activated[4];
        uint8_t protocol = activated[5];
        printf("tag %d: interface %02X, protocol %02X, technology %02X\n", tags, interface,
               protocol, activated[6]);

        std::vector<uint8_t> answer;
        if (protocol == 0x02) {
            bool ok = stack.exchange({0x30, 0x00}, &answer);
            printf("READ page 0: %s %s\n", ok ? "ok" : "no answer",
                   hex(answer.data(), answer.size()).c_str());
            ok = stack.exchange({0x30, 0x04}, &answer);
            printf("READ page 4: %s %s\n", ok ? "ok" : "no answer",
                   hex(answer.data(), answer.size()).c_str());
        } else if (protocol == 0x04) {
            bool ok = stack.exchange(
                    {0x00, 0xA4, 0x04, 0x00, 0x07, 0xD2, 0x76, 0x00, 0x00, 0x85, 0x01, 0x01, 0x00},
                    &answer);
            printf("SELECT NDEF application: %s %s\n", ok ? "ok" : "no answer",
                   hex(answer.data(), answer.size()).c_str());
        }

        if (protocol == 0x02 || protocol == 0x04) {
            // Sleep and wake up, the way the stack resets a tag.
            stack.send({0x21, 0x06, 0x01, 0x01});
            bool slept = stack.waitFor({0x61, 0x06, 0x02, 0x01, 0x00}, 5000, nullptr);
            stack.send({0x21, 0x04, 0x03, 0x01, protocol, interface});
            bool woke = slept && stack.waitFor({0x61, 0x05}, 5000, nullptr);
            printf("sleep and wake up: %s\n", woke ? "ok" : "FAILED");
            if (!woke) stack.fail();

            int present = 0;
            while (std::chrono::steady_clock::now() < deadline && tagAnswers(stack, protocol)) {
                present++;
                usleep(250000);
            }
            printf("tag left (or time up) after %d presence checks\n", present);
        }

        stack.send({0x21, 0x06, 0x01, 0x03});
        bool back = stack.waitFor({0x61, 0x06, 0x02, 0x03, 0x00}, 10000, nullptr);
        printf("back to discovery: %s\n", back ? "ok" : "FAILED");
        if (!back) {
            stack.fail();
            break;
        }
    }
    printf("%d tag(s) seen\n", tags);

    stack.command("RF_DEACTIVATE to idle", {0x21, 0x06, 0x01, 0x00}, {0x41, 0x06, 0x01, 0x00});
    stack.command("RF_DISCOVER again", {0x21, 0x03, 0x03, 0x01, 0x00, 0x01},
                  {0x41, 0x03, 0x01, 0x00});
    stack.command("RF_DEACTIVATE to idle", {0x21, 0x06, 0x01, 0x00}, {0x41, 0x06, 0x01, 0x00});

    printf("close\n");
    controller.close();
    if (!stack.waitEvent(HalEvent::kCloseDone, 15000)) {
        printf("no CLOSE_CPLT: FAILED\n");
        stack.fail();
    }

    // NFC switched off and on again in the same process.
    printf("open again\n");
    controller.open();
    if (!stack.waitEvent(HalEvent::kOpenDone, 30000)) {
        printf("the chip did not come up the second time: FAILED\n");
        stack.fail();
    } else {
        stack.command("CORE_RESET", {0x20, 0x00, 0x01, 0x00},
                      {0x40, 0x00, 0x03, 0x00, 0x10, 0x00});
        stack.command("RF_DISCOVER", {0x21, 0x03, 0x03, 0x01, 0x00, 0x01},
                      {0x41, 0x03, 0x01, 0x00});
        usleep(1500000);
    }
    printf("close\n");
    controller.close();
    if (!stack.waitEvent(HalEvent::kCloseDone, 15000)) {
        printf("no CLOSE_CPLT: FAILED\n");
        stack.fail();
    }
    printf("%d failure(s)\n", stack.failures());
    return stack.failures() == 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    if (argc >= 2 && strcmp(argv[1], "nci") == 0) {
        return nciTest(argc >= 3 ? atoi(argv[2]) : 10);
    }
    if (argc >= 2 && strcmp(argv[1], "chip") == 0) {
        int seconds = 10;
        bool writeEeprom = false;
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--write-eeprom") == 0) {
                writeEeprom = true;
            } else {
                seconds = atoi(argv[i]);
            }
        }
        return chipTest(seconds, writeEeprom);
    }
    fprintf(stderr, "usage: %s chip [seconds] [--write-eeprom]\n       %s nci [seconds]\n", argv[0],
            argv[0]);
    return 2;
}
