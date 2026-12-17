/*
 * Copyright (C) 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "nfc-pn544"

#include "Pn544.h"

#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <memory>
#include <mutex>

#include <log/log.h>

extern "C" {
#include <phDal4Nfc_messageQueueLib.h>
#include <phNfcConfig.h>
#include <phNfcIoctlCode.h>
}

#include "pn544_board.h"

namespace pn544 {

namespace {

// libnfc-nxp is not reentrant. This lock is held around every call into it
// and around every callback it makes.
std::recursive_mutex gLibLock;

// The queue on which the library posts its callbacks, and the thread that
// runs them.
phLibNfc_sConfig_t gDriverConfig;
bool gHaveQueue = false;
pthread_t gClientThread;
std::atomic<bool> gClientRunning{false};

// One pending library call. It lives on the heap because the library keeps
// pointers into it until the callback comes: when the caller gives up
// waiting, the callback frees it.
struct Pending {
    sem_t sem;
    bool done = false;       // guarded by gLibLock
    bool abandoned = false;  // guarded by gLibLock
    NFCSTATUS status = NFCSTATUS_FAILED;

    // Buffers the library reads from and writes to
    std::vector<uint8_t> in;
    std::vector<uint8_t> out;
    phNfc_sData_t inParam = {};
    phNfc_sData_t outParam = {};
    phLibNfc_sTransceiveInfo_t xfer = {};

    // Results
    bool hasInfo = false;
    phLibNfc_sRemoteDevInformation_t info = {};
    std::vector<uint8_t> data;

    Pending() { sem_init(&sem, 0, 0); }
    ~Pending() { sem_destroy(&sem); }
};

// End of a library call. Runs on the client thread, with gLibLock held.
void complete(Pending* p, NFCSTATUS status) {
    if (p->abandoned) {
        delete p;
        return;
    }
    p->status = status;
    p->done = true;
    sem_post(&p->sem);
}

bool await(Pending* p, int timeoutMs) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += timeoutMs / 1000;
    ts.tv_nsec += (timeoutMs % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec++;
        ts.tv_nsec -= 1000000000L;
    }
    while (sem_timedwait(&p->sem, &ts) == -1) {
        if (errno == EINTR) continue;
        std::lock_guard<std::recursive_mutex> lock(gLibLock);
        if (p->done) return true;
        p->abandoned = true;
        return false;
    }
    return true;
}

// Makes a library call that answers through a callback and waits for the
// callback. Returns the call's record, or null when the library refused the
// call (*refused then holds its status) or no callback came in time.
std::unique_ptr<Pending> run(const char* what, int timeoutMs,
                             const std::function<NFCSTATUS(Pending*)>& start,
                             NFCSTATUS* refused = nullptr) {
    Pending* p = new Pending;
    NFCSTATUS status;
    {
        std::lock_guard<std::recursive_mutex> lock(gLibLock);
        status = start(p);
    }
    if (refused != nullptr) *refused = status;
    if (PHNFCSTATUS(status) != NFCSTATUS_PENDING) {
        ALOGW("%s: not started, status 0x%04x", what, status);
        delete p;
        return nullptr;
    }
    if (!await(p, timeoutMs)) {
        ALOGE("%s: no answer in %d ms", what, timeoutMs);
        return nullptr;
    }
    return std::unique_ptr<Pending>(p);
}

bool ok(const std::unique_ptr<Pending>& p) {
    return p != nullptr && PHNFCSTATUS(p->status) == NFCSTATUS_SUCCESS;
}

void onResponse(void* context, NFCSTATUS status) {
    complete(static_cast<Pending*>(context), status);
}

void onSeSetMode(void* context, phLibNfc_Handle /*handle*/, NFCSTATUS status) {
    complete(static_cast<Pending*>(context), status);
}

void onIoctl(void* context, phNfc_sData_t* /*out*/, NFCSTATUS status) {
    complete(static_cast<Pending*>(context), status);
}

void onConnect(void* context, phLibNfc_Handle /*handle*/,
               phLibNfc_sRemoteDevInformation_t* info, NFCSTATUS status) {
    Pending* p = static_cast<Pending*>(context);
    if (!p->abandoned && info != nullptr) {
        p->info = *info;
        p->hasInfo = true;
    }
    complete(p, status);
}

void onDisconnect(void* context, phLibNfc_Handle /*handle*/, NFCSTATUS status) {
    complete(static_cast<Pending*>(context), status);
}

void onTransceive(void* context, phLibNfc_Handle /*handle*/, phNfc_sData_t* response,
                  NFCSTATUS status) {
    Pending* p = static_cast<Pending*>(context);
    if (!p->abandoned && response != nullptr && response->buffer != nullptr) {
        p->data.assign(response->buffer, response->buffer + response->length);
    }
    complete(p, status);
}

void onFound(void* context, phLibNfc_RemoteDevList_t* list, uint8_t count, NFCSTATUS status) {
    auto* found = static_cast<Chip::FoundCallback*>(context);
    if (PHNFCSTATUS(status) == NFCSTATUS_DESELECTED) {
        ALOGI("target deselected");
        return;
    }
    if (list == nullptr || count == 0) {
        ALOGW("discovery notification without a target, status 0x%04x", status);
        return;
    }
    std::vector<Target> targets;
    for (uint8_t i = 0; i < count; i++) {
        if (list[i].psRemoteDevInfo == nullptr) continue;
        Target t;
        t.handle = list[i].hTargetDev;
        t.info = *list[i].psRemoteDevInfo;
        targets.push_back(t);
    }
    if (targets.empty() || !*found) return;
    (*found)(targets, PHNFCSTATUS(status) == NFCSTATUS_MULTIPLE_PROTOCOLS);
}

void* clientThread(void*) {
    pthread_setname_np(pthread_self(), "pn544-client");
    while (gClientRunning) {
        phDal4Nfc_Message_Wrapper_t wrapper;
        if (phDal4Nfc_msgrcv(gDriverConfig.nClientId, &wrapper, sizeof(phLibNfc_Message_t), 0,
                             0) == -1) {
            continue;
        }
        if (wrapper.msg.eMsgType != PH_LIBNFC_DEFERREDCALL_MSG) continue;
        auto* call = static_cast<phLibNfc_DeferredCall_t*>(wrapper.msg.pMsgData);
        if (call == nullptr || call->pCallback == nullptr) continue;
        std::lock_guard<std::recursive_mutex> lock(gLibLock);
        call->pCallback(call->pParameter);
    }
    return nullptr;
}

phLibNfc_DeferredCall_t gStopCall;

void stopClientCall(void*) {
    gClientRunning = false;
}

void stopClientThread() {
    if (!gClientRunning) return;
    // Let callbacks that are on their way arrive first.
    usleep(50000);
    gStopCall.pCallback = stopClientCall;
    gStopCall.pParameter = nullptr;
    phDal4Nfc_Message_Wrapper_t wrapper;
    memset(&wrapper, 0, sizeof(wrapper));
    wrapper.mtype = 1;
    wrapper.msg.eMsgType = PH_LIBNFC_DEFERREDCALL_MSG;
    wrapper.msg.pMsgData = &gStopCall;
    wrapper.msg.Size = sizeof(gStopCall);
    phDal4Nfc_msgsnd(gDriverConfig.nClientId, &wrapper, sizeof(phLibNfc_Message_t), 0);
    pthread_join(gClientThread, nullptr);
}

phLibNfc_sADD_Cfg_t discoveryConfig(unsigned techMask, unsigned periodMs) {
    phLibNfc_sADD_Cfg_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    if (techMask != 0) {
        cfg.PollDevInfo.PollCfgInfo.EnableIso14443A = (techMask & kPollA) != 0;
        cfg.PollDevInfo.PollCfgInfo.EnableIso14443B = (techMask & kPollB) != 0;
        cfg.PollDevInfo.PollCfgInfo.EnableFelica212 = (techMask & kPollF) != 0;
        cfg.PollDevInfo.PollCfgInfo.EnableFelica424 = (techMask & kPollF) != 0;
        cfg.PollDevInfo.PollCfgInfo.EnableIso15693 = (techMask & kPollV) != 0;
        cfg.PollDevInfo.PollCfgInfo.EnableNfcActive = 0;
        // Reader only: this service has no card emulation.
        cfg.PollDevInfo.PollCfgInfo.DisableCardEmulation = 1;
    }
    // Time between two polls, in microseconds.
    cfg.Duration = periodMs * 1000;
    // No peer-to-peer in either direction.
    cfg.NfcIP_Mode = phNfc_eDefaultP2PMode;
    cfg.NfcIP_Target_Mode = 0;
    cfg.NfcIP_Tgt_Disable = TRUE;
    return cfg;
}

}  // namespace

bool Chip::open() {
    if (mOpen) return true;

    if (!gHaveQueue) {
        gDriverConfig.nClientId = phDal4Nfc_msgget(0, 0600);
        gHaveQueue = true;
    }

    NFCSTATUS status;
    {
        std::lock_guard<std::recursive_mutex> lock(gLibLock);
        status = phLibNfc_Mgt_ConfigureDriver(&gDriverConfig, &mHwRef);
    }
    if (PHNFCSTATUS(status) != NFCSTATUS_SUCCESS &&
        PHNFCSTATUS(status) != NFCSTATUS_ALREADY_INITIALISED) {
        ALOGE("driver configuration failed, status 0x%04x", status);
        return false;
    }
    mDriverUp = true;

    gClientRunning = true;
    if (pthread_create(&gClientThread, nullptr, clientThread, nullptr) != 0) {
        ALOGE("no client thread: %s", strerror(errno));
        gClientRunning = false;
        close();
        return false;
    }

    auto init = run("initialize", 20000, [this](Pending* p) {
        return phLibNfc_Mgt_Initialize(mHwRef, onResponse, p);
    });
    if (!ok(init)) {
        ALOGE("the PN544 did not come up%s", init ? "" : " (no answer)");
        close();
        return false;
    }
    mOpen = true;

    Version v;
    if (getVersion(&v)) {
        ALOGI("PN544 up: firmware 0x%08x, hardware 0x%08x, model %u, HCI %u", v.firmware,
              v.hardware, v.model, v.hci);
    }

    if (!secureElementsOff()) ALOGW("could not switch the secure elements off");
    resetTimeouts();
    return true;
}

void Chip::close() {
    if (mOpen) {
        auto deinit = run("deinitialize", 5000, [this](Pending* p) {
            return phLibNfc_Mgt_DeInitialize(mHwRef, onResponse, p);
        });
        if (!ok(deinit)) ALOGE("the library did not shut down cleanly");
        mOpen = false;
    }
    stopClientThread();
    if (mDriverUp) {
        std::lock_guard<std::recursive_mutex> lock(gLibLock);
        NFCSTATUS status = phLibNfc_Mgt_UnConfigureDriver(mHwRef);
        if (PHNFCSTATUS(status) != NFCSTATUS_SUCCESS) {
            ALOGE("driver release failed, status 0x%04x", status);
        }
        mDriverUp = false;
    }
    mFound = nullptr;
}

bool Chip::getVersion(Version* version) {
    if (!mOpen) return false;
    phLibNfc_StackCapabilities_t caps;
    memset(&caps, 0, sizeof(caps));
    std::lock_guard<std::recursive_mutex> lock(gLibLock);
    NFCSTATUS status = phLibNfc_Mgt_GetstackCapabilities(&caps, this);
    if (PHNFCSTATUS(status) != NFCSTATUS_SUCCESS) return false;
    version->firmware = caps.psDevCapabilities.fw_version;
    version->hardware = caps.psDevCapabilities.hw_version;
    version->model = caps.psDevCapabilities.model_id;
    version->hci = caps.psDevCapabilities.hci_version;
    memcpy(version->full, caps.psDevCapabilities.full_version, sizeof(version->full));
    return true;
}

bool Chip::secureElementsOff() {
    phLibNfc_SE_List_t list[PHLIBNFC_MAXNO_OF_SE];
    uint8_t count = PHLIBNFC_MAXNO_OF_SE;
    {
        std::lock_guard<std::recursive_mutex> lock(gLibLock);
        NFCSTATUS status = phLibNfc_SE_GetSecureElementList(list, &count);
        if (PHNFCSTATUS(status) != NFCSTATUS_SUCCESS) return false;
    }
    bool allOff = true;
    for (uint8_t i = 0; i < count; i++) {
        phLibNfc_Handle handle = list[i].hSecureElement;
        auto off = run("secure element off", 5000, [handle](Pending* p) {
            return phLibNfc_SE_SetMode(handle, phLibNfc_SE_ActModeOff, onSeSetMode, p);
        });
        if (off == nullptr) allOff = false;
    }
    return allOff;
}

bool Chip::eepromRead(uint16_t address, uint8_t* value) {
    if (!mOpen) return false;
    auto read = run("EEPROM read", 5000, [this, address](Pending* p) {
        p->in = {0x00, static_cast<uint8_t>(address >> 8), static_cast<uint8_t>(address)};
        p->out.assign(16, 0);
        p->inParam.buffer = p->in.data();
        p->inParam.length = p->in.size();
        p->outParam.buffer = p->out.data();
        p->outParam.length = p->out.size();
        return phLibNfc_Mgt_IoCtl(mHwRef, NFC_MEM_READ, &p->inParam, &p->outParam, onIoctl, p);
    });
    if (!ok(read)) return false;
    *value = read->out[0];
    return true;
}

bool Chip::eepromWrite(uint16_t address, uint8_t value) {
    if (!mOpen) return false;
    auto write = run("EEPROM write", 5000, [this, address, value](Pending* p) {
        p->in = {0x00, static_cast<uint8_t>(address >> 8), static_cast<uint8_t>(address), value};
        p->out.assign(16, 0);
        p->inParam.buffer = p->in.data();
        p->inParam.length = p->in.size();
        p->outParam.buffer = p->out.data();
        p->outParam.length = p->out.size();
        return phLibNfc_Mgt_IoCtl(mHwRef, NFC_MEM_WRITE, &p->inParam, &p->outParam, onIoctl, p);
    });
    return ok(write);
}

int Chip::applyBoardEeprom(bool dryRun) {
    size_t count = 0;
    const uint8_t* table = pn544_board_eeprom(&count);
    int changed = 0;
    for (size_t i = 0; i < count; i++) {
        const uint8_t* entry = table + i * 4;
        uint16_t address = static_cast<uint16_t>(entry[1] << 8 | entry[2]);
        uint8_t current = 0;
        if (!eepromRead(address, &current)) {
            ALOGE("EEPROM 0x%04x: read failed", address);
            return -1;
        }
        if (current == entry[3]) continue;
        ALOGI("EEPROM 0x%04x: 0x%02x, board value 0x%02x%s", address, current, entry[3],
              dryRun ? " (not written)" : "");
        changed++;
        if (dryRun) continue;
        if (!eepromWrite(address, entry[3])) {
            ALOGE("EEPROM 0x%04x: write failed", address);
            return -1;
        }
    }
    return changed;
}

bool Chip::configureDiscovery(unsigned techMask, bool resume) {
    phLibNfc_sADD_Cfg_t cfg = discoveryConfig(techMask, mPeriodMs);
    phLibNfc_eDiscoveryConfigMode_t mode = resume ? NFC_DISCOVERY_RESUME : NFC_DISCOVERY_CONFIG;
    // The library answers "busy" while an earlier operation is finishing.
    for (int attempt = 0; attempt < 4; attempt++) {
        NFCSTATUS refused = NFCSTATUS_SUCCESS;
        auto configure = run(
                "configure discovery", 10000,
                [cfg, mode](Pending* p) {
                    return phLibNfc_Mgt_ConfigureDiscovery(mode, cfg, onResponse, p);
                },
                &refused);
        if (configure != nullptr) return PHNFCSTATUS(configure->status) == NFCSTATUS_SUCCESS;
        if (PHNFCSTATUS(refused) != NFCSTATUS_BUSY) return false;
        usleep(300000);
    }
    return false;
}

bool Chip::startPolling(unsigned techMask, unsigned periodMs, FoundCallback found) {
    if (!mOpen) return false;
    {
        std::lock_guard<std::recursive_mutex> lock(gLibLock);
        mFound = std::move(found);
        phLibNfc_Registry_Info_t registry;
        memset(&registry, 0, sizeof(registry));
        registry.MifareUL = 1;
        registry.MifareStd = 1;
        registry.ISO14443_4A = 1;
        registry.ISO14443_4B = 1;
        registry.Jewel = 1;
        registry.Felica = 1;
        registry.ISO15693 = 1;
        registry.NFC = 0;
        NFCSTATUS status = phLibNfc_RemoteDev_NtfRegister(&registry, onFound, &mFound);
        if (PHNFCSTATUS(status) != NFCSTATUS_SUCCESS) {
            ALOGE("registering for tags failed, status 0x%04x", status);
            return false;
        }
    }
    mTechMask = techMask;
    mPeriodMs = periodMs < 100 ? 100 : (periodMs > 2000 ? 2000 : periodMs);
    resetTimeouts();
    return configureDiscovery(mTechMask, false);
}

bool Chip::resumePolling() {
    if (!mOpen) return false;
    resetTimeouts();
    return configureDiscovery(mTechMask, true);
}

bool Chip::stopPolling() {
    if (!mOpen) return false;
    return configureDiscovery(0, false);
}

bool Chip::connect(phLibNfc_Handle handle, phLibNfc_sRemoteDevInformation_t* info) {
    if (!mOpen) return false;
    auto connect = run("connect", 5000, [handle](Pending* p) {
        return phLibNfc_RemoteDev_Connect(handle, onConnect, p);
    });
    if (!ok(connect)) return false;
    if (info != nullptr && connect->hasInfo) *info = connect->info;
    return true;
}

bool Chip::reconnect(phLibNfc_Handle handle) {
    if (!mOpen) return false;
    auto reconnect = run("reconnect", 5000, [handle](Pending* p) {
        return phLibNfc_RemoteDev_ReConnect(handle, onConnect, p);
    });
    return ok(reconnect);
}

bool Chip::disconnect(phLibNfc_Handle handle, bool restartPolling) {
    if (!mOpen) return false;
    resetTimeouts();
    NFCSTATUS refused = NFCSTATUS_SUCCESS;
    auto disconnect = run(
            "disconnect", 5000,
            [handle](Pending* p) {
                return phLibNfc_RemoteDev_Disconnect(handle, NFC_DISCOVERY_CONTINUE, onDisconnect,
                                                     p);
            },
            &refused);
    bool done = ok(disconnect);
    if (disconnect == nullptr && PHNFCSTATUS(refused) == NFCSTATUS_TARGET_NOT_CONNECTED) {
        done = true;
    }
    if (!restartPolling) return stopPolling() && done;
    // Without a disconnect the library does not go back to polling by itself.
    if (disconnect == nullptr) return resumePolling() && done;
    return done;
}

bool Chip::isPresent(phLibNfc_Handle handle) {
    if (!mOpen) return false;
    auto check = run("presence check", 5000, [handle](Pending* p) {
        return phLibNfc_RemoteDev_CheckPresence(handle, onResponse, p);
    });
    return ok(check);
}

Xfer Chip::transceive(phLibNfc_Handle handle, phNfc_uCmdList_t cmd, uint8_t addr,
                      const uint8_t* tx, size_t txLen, std::vector<uint8_t>* rx) {
    if (!mOpen) return Xfer::kError;
    NFCSTATUS refused = NFCSTATUS_SUCCESS;
    auto xfer = run(
            "transceive", 10000,
            [=](Pending* p) {
                p->in.assign(tx, tx + txLen);
                p->out.assign(1024, 0);
                p->xfer.cmd = cmd;
                p->xfer.addr = addr;
                p->xfer.sSendData.buffer = p->in.data();
                p->xfer.sSendData.length = p->in.size();
                p->xfer.sRecvData.buffer = p->out.data();
                p->xfer.sRecvData.length = p->out.size();
                return phLibNfc_RemoteDev_Transceive(handle, &p->xfer, onTransceive, p);
            },
            &refused);
    NFCSTATUS status = xfer != nullptr ? xfer->status : refused;
    if (xfer == nullptr && PHNFCSTATUS(refused) == NFCSTATUS_PENDING) return Xfer::kError;
    switch (PHNFCSTATUS(status)) {
        case NFCSTATUS_SUCCESS:
            if (xfer == nullptr) return Xfer::kError;
            *rx = std::move(xfer->data);
            return Xfer::kOk;
        case NFCSTATUS_RF_TIMEOUT:
            return Xfer::kTimeout;
        case NFCSTATUS_TARGET_LOST:
        case NFCSTATUS_TARGET_NOT_CONNECTED:
            return Xfer::kLost;
        default:
            ALOGD("transceive: status 0x%04x", status);
            return Xfer::kError;
    }
}

void Chip::setRawTimeout(uint8_t exponent) {
    std::lock_guard<std::recursive_mutex> lock(gLibLock);
    phLibNfc_SetMifareRawTimeout(exponent);
}

void Chip::setIsoTimeout(uint8_t exponent) {
    std::lock_guard<std::recursive_mutex> lock(gLibLock);
    // Bit 4 switches the timeout on.
    phLibNfc_SetIsoXchgTimeout(static_cast<uint8_t>(0x10 | (exponent & 0x0F)));
}

void Chip::resetTimeouts() {
    std::lock_guard<std::recursive_mutex> lock(gLibLock);
    phLibNfc_SetIsoXchgTimeout(NXP_ISO_XCHG_TIMEOUT);
    phLibNfc_SetHciTimeout(NXP_NFC_HCI_TIMEOUT);
    phLibNfc_SetFelicaTimeout(NXP_FELICA_XCHG_TIMEOUT);
    phLibNfc_SetMifareRawTimeout(NXP_MIFARE_XCHG_TIMEOUT);
}

}  // namespace pn544
