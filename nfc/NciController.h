/*
 * Copyright (C) 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <stdint.h>

#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

#include "Pn544.h"

namespace pn544 {

enum class HalEvent {
    kOpenDone,
    kCloseDone,
    kPostInitDone,
    kPreDiscoverDone,
};

// An NCI 1.0 controller in software.
//
// Android's NFC stack talks NCI to the NFC controller. The PN544 is older
// than NCI, so this class plays the controller: it answers the NCI commands
// of the stack and carries them out with libnfc-nxp (Chip). It is a reader
// only: tags of the types 1 to 5, no card emulation, no peer-to-peer and no
// secure element.
//
// The calls return at once. The work is done in order on one thread, and the
// answers go to the two sinks from that thread.
class NciController {
  public:
    using DataSink = std::function<void(const std::vector<uint8_t>& packet)>;
    using EventSink = std::function<void(HalEvent event, bool ok)>;

    NciController();
    ~NciController();

    void setSinks(DataSink data, EventSink events);

    void open();
    void close();
    void powerCycle();
    void coreInitialized();
    void preDiscover();
    // One NCI packet from the stack.
    void write(std::vector<uint8_t> packet);

    // Waits until everything asked for so far is done.
    void flush();

    void setVerbose(bool verbose) { mVerbose = verbose; }
    bool verbose() const { return mVerbose; }

  private:
    enum class Rf {
        kIdle,        // RFST_IDLE
        kDiscovery,   // RFST_DISCOVERY
        kPollActive,  // RFST_POLL_ACTIVE
        kHostSelect,  // RFST_W4_HOST_SELECT, after a deactivation to sleep
    };

    void post(std::function<void()> task);
    void run();

    void doOpen();
    void doClose();
    void stopRf();

    void onPacket(const std::vector<uint8_t>& packet);
    void onCoreCommand(uint8_t oid, const std::vector<uint8_t>& payload);
    void onRfCommand(uint8_t oid, const std::vector<uint8_t>& payload);
    void onNfceeCommand(uint8_t oid, const std::vector<uint8_t>& payload);
    void onPropCommand(uint8_t oid, const std::vector<uint8_t>& payload);
    void onData(const std::vector<uint8_t>& payload);

    void onDiscover(const std::vector<uint8_t>& payload);
    void onSelect(const std::vector<uint8_t>& payload);
    void onDeactivate(const std::vector<uint8_t>& payload);
    void onFound(unsigned generation, const std::vector<Target>& targets);

    bool startChipPolling();
    void restartChipPolling();
    bool classify(const Target& target);
    void sendActivated();
    unsigned pollPeriodMs() const;

    void respond(uint8_t gid, uint8_t oid, const std::vector<uint8_t>& payload);
    void notify(uint8_t gid, uint8_t oid, const std::vector<uint8_t>& payload);
    void sendData(const std::vector<uint8_t>& payload);
    void send(const std::vector<uint8_t>& packet);

    Chip mChip;
    DataSink mDataSink;
    EventSink mEventSink;
    bool mVerbose = false;

    // Work queue
    std::thread mThread;
    std::mutex mLock;
    std::condition_variable mCond;
    std::deque<std::function<void()>> mTasks;
    bool mBusy = false;
    bool mQuit = false;

    // NCI state, touched on the work thread only
    Rf mRf = Rf::kIdle;
    bool mPolling = false;
    unsigned mPollMask = 0;
    unsigned mGeneration = 0;
    std::map<uint8_t, std::vector<uint8_t>> mConfig;

    // The active tag
    Target mTarget;
    uint8_t mMode = 0;
    uint8_t mProtocol = 0;
    uint8_t mInterface = 0;
    std::vector<uint8_t> mSegments;  // data from the stack that came in parts
};

}  // namespace pn544
