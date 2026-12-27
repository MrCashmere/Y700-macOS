// SPDX-License-Identifier: BSD-2-Clause-Patent
// Drive the generated transfer/configuration exits through the real fallback and stop owner.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "GeniSpi.h"
#include "FirmwareFixture.h"
#include "FcTouchImage.h"
#include "TouchDmaSmmu.h"

using namespace erhaitouch::genispi;
static uint64_t tick;
static uint64_t nowUs() { return tick; }
static void IODelay(uint32_t us) { tick += us; }
static void IOLog(const char *, ...) {}
#define OSSafeReleaseNULL(p) do { if (p) (p) = nullptr; } while (false)
static uint8_t input[erhai::imageSize];
struct IOBufferMemoryDescriptor { const void *getBytesNoCopy() { return input; } };

enum class Late { none, tx, rx, master };
enum class Fault { ahb, master, timeout, active, precheck, configure, readback, none };
struct Device {
    Fault fault;
    unsigned done, later = 3, txResets = 0, rxResets = 0, irqMasks = 0;
    unsigned detaches = 0, drops = 0, rebinds = 0, configs = 0, transfers = 0;
    uint32_t tx = kDmaResetDone, rx = kDmaResetDone, master = 0;
    uint32_t stopping = 0, dmaFailCount = 0, dmaWakeRebinds = 0, geniClockHz = kDmaTargetSpiHz;
    uint64_t dmaXferCount = 0;
    bool geniDmaActive = true, dmaSeClocked = true, dmaSmmuInstalled = true, dmaSmmuPinRetained = false;
    bool active = false, sleep = false, pins = true;
    bool duplex = false, rxFirst = false, polling = false, payload = false;
    Late late = Late::none;
    unsigned txPolls = 0, rxPolls = 0, cacheStep = 0, txEnables = 0, rxEnables = 0;
    static inline Device *traced = nullptr;
    uint8_t txData[4]{}, rxData[4]{};
    uint8_t *dmaTxVirt = txData, *dmaRxVirt = rxData;
    uintptr_t smmuVa = 0;
    erhaitouch::dmasmmu::Plan dmaSmmuPlan{};
    void *smmuMap = nullptr, *geniSeMap = nullptr, *geniQupMap = nullptr, *geniGccMap = nullptr;
    void *geniSe = this, *geniQup = nullptr, *geniGcc = nullptr;
    Device(Fault f, unsigned bits) : fault(f), done(bits) {
        active = f == Fault::active || f == Fault::configure || f == Fault::readback;
    }
    uint32_t mmioRd(void *, uint32_t off) {
        switch (off) {
            case kDmaModeEn: return fault == Fault::precheck ? 0 : kDmaModeEnable;
            case kGeniStatus:
                if (polling && late == Late::tx) tx |= kDmaAhbErr;
                if (polling && late == Late::rx) rx |= kDmaAhbErr;
                if (polling && late == Late::master) master |= kMCmdErrors;
                return active ? kMCmdActive : 0;
            case kMIrqStatus: return master;
            case kDmaTxIrqStat:
                if (polling && ++txPolls == (rxFirst ? 2u : 1u)) tx |= kDmaDone;
                return tx;
            case kDmaRxIrqStat:
                if (polling && ++rxPolls == (rxFirst ? 1u : 2u)) rx |= kDmaDone;
                return rx;
            case kSerMClkCfg: return fault == Fault::readback ? 0 : kSerClkEnable;
            default: return 0;
        }
    }
    void mmioWr(void *, uint32_t off, uint32_t value) {
        switch (off) {
            case kMCmdCtrl: active = false; break;
            case kMIrqClear: master &= ~value; break;
            case kDmaTxIrqClr: tx &= ~value; break;
            case kDmaRxIrqClr: rx &= ~value; break;
            case kSeIrqEn: if (value) ++configs; else ++irqMasks; break;
            case kDmaRxIrqEnSet: case kDmaTxIrqEnSet:
                assert((value & (kDmaDone | kDmaAhbErr)) == (kDmaDone | kDmaAhbErr));
                if (off == kDmaTxIrqEnSet) ++txEnables; else ++rxEnables;
                break;
            case kDmaRxLen:
                assert(duplex && cacheStep == 2 && value == 4);
                cacheStep = 3;
                break;
            case kDmaTxLen:
                ++transfers;
                if (duplex) {
                    assert(cacheStep == 3 && value == 4);
                    cacheStep = 4;
                    polling = true;
                    break;
                }
                if (fault == Fault::ahb) tx |= kDmaAhbErr;
                if (fault == Fault::master) master = kMCmdErrors;
                if (fault == Fault::none) tx |= kDmaDone;
                break;
            case kDmaTxFsmRst:
                polling = false;
                if ((++txResets == 1 ? done : later) & 1) tx |= kDmaResetDone;
                break;
            case kDmaRxFsmRst:
                if ((++rxResets == 1 ? done : later) & 2) rx |= kDmaResetDone;
                break;
        }
    }
    static uint32_t smmuMmioRd(uintptr_t, uint32_t) { assert(false); return 0; }
    static void dmaCacheClean(void *ptr, size_t bytes) {
        if (!traced) { assert(bytes == 1); return; }
        assert(ptr == traced->dmaTxVirt && !traced->cacheStep);
        if (!traced->duplex) {
            const uint8_t page[] = {0xff, 0x26, 0x12};
            assert(bytes == sizeof page && !memcmp(ptr, page, bytes));
            return;
        }
        const uint8_t expected[] = {1, 2, uint8_t(traced->payload ? 3 : 0), 0};
        assert(bytes == sizeof expected && !memcmp(ptr, expected, bytes));
        traced->cacheStep = 1;
    }
    static void dmaCacheCleanInval(void *ptr, size_t bytes) {
        assert(traced && traced->cacheStep == 1 && ptr == traced->dmaRxVirt && bytes == 4);
        for (uint8_t byte : traced->rxData) assert(byte == 0xa5);
        traced->cacheStep = 2;
    }
    static void dmaCacheInval(void *ptr, size_t bytes) {
        assert(traced && traced->cacheStep == 4 && ptr == traced->dmaRxVirt && bytes == 4);
        assert(traced->txPolls >= 2 && traced->rxPolls >= 2);
        traced->rxData[2] = 7;
        traced->rxData[3] = 9;
        traced->cacheStep = 5;
    }
    bool dmaMapMmio() { ++rebinds; return true; }
    bool dmaEnsureSmmuReady() { ++rebinds; return true; }
    bool dmaInstallSmmu() { return true; }
    bool dmaDetachSmmu() {
        assert(!dmaSeClocked && !dmaSmmuPinRetained);
        if (dmaSmmuInstalled) ++detaches;
        dmaSmmuInstalled = false;
        return true;
    }
    void dmaDropBackingIfSafe() {
        assert(detaches == 1 && !dmaSmmuInstalled);
        if (dmaTxVirt) ++drops;
        dmaTxVirt = dmaRxVirt = nullptr;
    }
    void configureGeniDmaPins() { pins = true; }
    void configureBitbangPins() { pins = false; }
    void setProperty(const char *, uint64_t, unsigned) {}
    void setProperty(const char *, const char *) {}
    void setProperty(const char *, bool) {}
    void read(uint32_t, uint8_t *, unsigned) { assert(false); }
    void releasePen() {}
    void cancelAllTouches() {}
    bool shouldSleep() { return sleep; }
    bool transfer() {
        const uint8_t cmd = 1;
        return geniDmaXfer(&cmd, 1, nullptr, 0, nullptr, 0, 0);
    }
    bool download(const uint8_t *) {
        if (!geniDmaActive) return true;
        const bool ok = transfer();
        sleep = true;
        return ok;
    }
    bool geniDmaConfigureClockAndProbe(bool programSe) {
        ClockChoice choice{};
        choice.ok = true;
        choice.serClkCfg = kSerClkEnable;
        const unsigned depth = 16;
        dmaSeClocked = true;
#include "ResetCommands.inc"
#include "DmaLifecycle.inc"
    IOBufferMemoryDescriptor *firmware = nullptr;
    IOBufferMemoryDescriptor *reopened = nullptr;
    IOBufferMemoryDescriptor *loadImage() { assert(reopened); return reopened; }
    bool recoveryPending = true;
    struct { bool ok = true; unsigned clears = 0; void clear() { ++clears; } } irqPin;
#include "Reload.inc"
};

static void duplex(bool rxFirst, Late late) {
    Device d(Fault::none, 3);
    d.rxFirst = rxFirst;
    d.late = late;
    Device::traced = &d;
    const uint8_t prefix[] = {1, 2}, data = 3;
    for (unsigned pass = 1; pass <= 2; ++pass) {
        assert(d.geniDmaConfigureClockAndProbe(true) && d.txEnables == pass && d.rxEnables == pass);
        d.cacheStep = d.txPolls = d.rxPolls = 0;
        d.duplex = false;
        d.rx = kDmaEot;
        const uint8_t page[] = {0xff, 0x26, 0x12};
        assert(d.geniDmaXfer(page, 3, nullptr, 0, nullptr, 0, 0) && d.rx == kDmaEot);
        d.duplex = true;
        d.payload = pass == 2;
        memset(d.txData, 0x5a, sizeof(d.txData));
        memset(d.rxData, 0xa5, sizeof(d.rxData));
        uint8_t out[] = {0, 0};
        const bool ok = d.geniDmaXfer(prefix, 2, d.payload ? &data : nullptr, unsigned(d.payload), out, 2, 2);
        assert(ok == (late == Late::none));
        assert(d.txEnables == pass && d.rxEnables == pass);
        assert(d.txPolls == (rxFirst ? 3u : 2u) && d.rxPolls == (rxFirst ? 2u : 3u));
        if (late != Late::none) {
            assert(d.cacheStep == 4 && !out[0] && !out[1]);
            d.fallbackToBitbang("late");
            assert(d.txResets == 1 && d.rxResets == 1 && d.drops == 1);
            break;
        }
        assert(d.cacheStep == 5 && out[0] == 7 && out[1] == 9);
        assert(d.parkDma() && d.txResets == pass && d.rxResets == pass);
    }
    Device::traced = nullptr;
}
int main() {
    fixture::make(input, false);
    for (bool cached : {false, true}) {
        Device d(Fault::none, 3);
        IOBufferMemoryDescriptor buffer;
        d.dmaSeClocked = false;
        if (cached) d.firmware = &buffer;
        else d.reopened = &buffer;
        input[0x100] ^= 1;
        assert(!d.reloadCascadeFirmware() && d.recoveryPending && !d.irqPin.clears);
        assert(!d.rebinds && !d.transfers && !d.txResets && !d.rxResets && d.geniDmaActive);
        input[0x100] ^= 1;
    }
    puts("PASS bad cached and reopened header refused before wake binding");
    for (bool rxFirst : {false, true})
        for (auto late : {Late::none, Late::tx, Late::rx, Late::master}) duplex(rxFirst, late);
    puts("PASS staged duplex cache order, staggered completion, late error and reconfiguration");
    for (unsigned done = 0; done < 4; ++done) {
        for (Fault f : {Fault::ahb, Fault::master, Fault::timeout, Fault::active, Fault::precheck,
                        Fault::configure, Fault::readback, Fault::none}) {
            Device d(f, done);
            const bool probe = f == Fault::configure || f == Fault::readback;
            const bool ok = probe ? d.geniDmaConfigureClockAndProbe(true) : d.transfer();
            const bool idle = done == 3;
            assert(ok == (f == Fault::none || (f == Fault::configure && idle)));
            assert(d.configs == unsigned(probe && idle));
            assert(d.transfers == unsigned(!probe && f != Fault::active && f != Fault::precheck));
            if (ok) d.stopDma(); else d.fallbackToBitbang("fault");
            assert(d.dmaSmmuPinRetained == !idle && d.dmaStopFailed == !idle);
            assert(d.detaches == unsigned(idle) && d.drops == unsigned(idle));
            d.releaseDma();
            const unsigned expected = 1 + unsigned(probe && idle);
            assert(d.txResets == expected && d.rxResets == expected && d.irqMasks == 1);
            assert(d.dmaSmmuPinRetained == !idle && d.dmaStopFailed == !idle);
            assert(d.detaches == unsigned(idle) && d.drops == unsigned(idle));
        }
        if (done == 3) continue;
        Device after(Fault::readback, 3);
        after.later = done;
        assert(!after.geniDmaConfigureClockAndProbe(true) && after.configs == 1);
        after.fallbackToBitbang("readback");
        after.releaseDma();
        assert(after.txResets == 2 && after.rxResets == 2 && after.irqMasks == 1);
        assert(after.dmaSmmuPinRetained && !after.detaches && !after.drops);

        Device d(Fault::ahb, done);
        IOBufferMemoryDescriptor fw;
        assert(!d.loadController(&fw) && d.sleep);
        d.sleep = false;
        assert(!d.transfer() && d.transfers == 1);
        d.firmware = &fw;
        assert(d.reloadCascadeFirmware() && !d.recoveryPending && d.irqPin.clears == 1);
        assert(!d.geniDmaActive && !d.pins && !d.rebinds);
        d.startDma();
        assert(!d.geniDmaActive && !d.pins && !d.rebinds);
        d.releaseDma();
        assert(d.txResets == 1 && d.rxResets == 1 && d.irqMasks == 1);
        assert(!d.detaches && !d.drops && d.dmaSmmuPinRetained);
    }
    puts("PASS first SE-DMA reset binds fallback, late release and cancelled sleep");
}
