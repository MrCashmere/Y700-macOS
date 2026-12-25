// SPDX-License-Identifier: BSD-2-Clause-Patent
// Drive the generated transfer/configuration exits through the real fallback and stop owner.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "GeniSpi.h"
#include "TouchDmaSmmu.h"

using namespace erhaitouch::genispi;
static uint64_t tick;
static uint64_t nowUs() { return tick; }
static void IODelay(uint32_t us) { tick += us; }
static void IOLog(const char *, ...) {}
#define OSSafeReleaseNULL(p) do { if (p) (p) = nullptr; } while (false)
struct IOBufferMemoryDescriptor { const void *getBytesNoCopy() { return this; } };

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
            case kGeniStatus: return active ? kMCmdActive : 0;
            case kMIrqStatus: return master;
            case kDmaTxIrqStat: return tx;
            case kDmaRxIrqStat: return rx;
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
            case kDmaTxLen:
                ++transfers;
                if (fault == Fault::ahb) tx |= kDmaAhbErr;
                if (fault == Fault::master) master = kMCmdErrors;
                if (fault == Fault::none) tx |= kDmaDone;
                break;
            case kDmaTxFsmRst:
                if ((++txResets == 1 ? done : later) & 1) tx |= kDmaResetDone;
                break;
            case kDmaRxFsmRst:
                if ((++rxResets == 1 ? done : later) & 2) rx |= kDmaResetDone;
                break;
        }
    }
    static uint32_t smmuMmioRd(uintptr_t, uint32_t) { assert(false); return 0; }
    static void dmaCacheClean(void *, size_t bytes) { assert(bytes == 1); }
    static void dmaCacheCleanInval(void *, size_t) { assert(false); }
    static void dmaCacheInval(void *, size_t) { assert(false); }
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
    IOBufferMemoryDescriptor *loadImage() { assert(false); return nullptr; }
    bool recoveryPending = true;
    struct { bool ok = true; unsigned clears = 0; void clear() { ++clears; } } irqPin;
#include "Reload.inc"
};

int main() {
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
