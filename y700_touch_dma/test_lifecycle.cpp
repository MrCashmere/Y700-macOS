// SPDX-License-Identifier: BSD-2-Clause-Patent
// Execute the production teardown and fallback against a fake serial engine.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "GeniSpi.h"
#include "ErhaiTouchWake.h"

struct IOBufferMemoryDescriptor {
    const void *getBytesNoCopy() { return this; }
};
static void IOLog(const char *, ...) {}
#define OSSafeReleaseNULL(p) ((p) = nullptr)

struct Device {
    bool geniDmaActive = false, dmaSeClocked = false, dmaSmmuPinRetained = false;
    uint32_t geniClockHz = 9600000, dmaFailCount = 0, dmaWakeRebinds = 0, stopping = 0;
    uint64_t dmaXferCount = 0;
    bool mapped = true, bound = true, clock = true, idle = true, detach = true, sleep = false;
    void *smmuMap = nullptr, *geniSeMap = nullptr, *geniQupMap = nullptr, *geniGccMap = nullptr;
    uintptr_t smmuVa = 0;
    void *geniSe = nullptr, *geniQup = nullptr, *geniGcc = nullptr;
    bool dmaPins = false;
    unsigned stops = 0, detaches = 0, drops = 0, loads = 0;
    const char *mode = nullptr;
    void setProperty(const char *, uint64_t, unsigned) {}
    void setProperty(const char *, bool) {}
    void setProperty(const char *key, const char *value) {
        assert(!strcmp(key, "TouchSpiMode"));
        mode = value;
    }
    bool dmaMapMmio() { return mapped; }
    bool dmaInstallSmmu() { assert(mapped); return bound; }
    bool geniDmaConfigureClockAndProbe(bool program) {
        assert(mapped && bound && program);
        dmaSeClocked = clock;
        return clock;
    }
    void configureGeniDmaPins() { assert(dmaSeClocked); dmaPins = true; }
    void configureBitbangPins() { dmaPins = false; }
    void mmioWr(void *, uint32_t, uint32_t) { assert(false); }
    bool geniDmaQuiesceSe() { ++stops; return idle; }
    bool dmaDetachSmmu() {
        assert(!geniDmaActive && !dmaSeClocked && idle);
        ++detaches;
        dmaSmmuPinRetained = !detach;
        return detach;
    }
    void dmaDropBackingIfSafe() { assert(!dmaSmmuPinRetained && detaches > drops); ++drops; }
    bool readFault = false;
    unsigned released = 0, cancelled = 0;
    void releasePen() { ++released; }
    void cancelAllTouches() { ++cancelled; }
    void read(uint32_t addr, uint8_t *data, unsigned len) {
        assert(addr == 0x130900 && len <= 120);
        if (readFault) fallbackToBitbang("read");
        memset(data, 0, len);
    }
    bool shouldSleep() { return sleep; }
    bool download(const uint8_t *) {
        ++loads;
        assert(geniDmaActive == dmaPins);
        return !geniDmaActive;
    }
#include "DmaLifecycle.inc"
    unsigned frameSize = 65;
    bool pending = false, armed = false;
    void onSleep() { assert(false); }
    bool checkFirmwareAlive() { assert(false); return false; }
    bool reloadFirmware() {
        IOBufferMemoryDescriptor image;
        assert(cancelled && released && !geniDmaActive);
        return loadController(&image);
    }
    void syncPenAndUuid() {}
    bool irqLatched() { return pending; }
    void maskAndClearIrq() { pending = armed = false; }
    void armIrq() { armed = true; }
    bool readFrame() {
        uint8_t frame[120];
        return readTouchFrame(frame, frameSize);
    }
};

int main() {
    IOBufferMemoryDescriptor fw;
    for (unsigned size : {65u, 120u}) {
        Device d;
        d.startDma();
        erhaitouch::TouchWakeMachine wake;
        d.frameSize = size;
        d.pending = true;
        wake.step(d, false, true, false);
        assert(d.armed && !d.cancelled && !d.released);
        d.readFault = d.pending = true;
        assert(wake.step(d, false, true, false) == erhaitouch::kDrainYieldMs);
        assert(wake.forceReload && !d.armed && !d.dmaPins && !d.geniDmaActive);
        d.readFault = false;
        d.pending = true;
        wake.step(d, false, true, false);
        assert(d.armed && d.loads == 1 && wake.reloads == 1 && wake.drainedFrames == 3);
        assert(d.released == 1 && d.cancelled == 1);
    }
    for (unsigned i = 0; i < 2; ++i) {
        Device d;
        d.startDma();
        d.idle = i == 0;
        if (!d.parkDma()) d.fallbackToBitbang("sleep-quiesce");
        assert(d.geniDmaActive == d.idle && d.dmaPins == d.idle);
        d.releaseDma();
        assert(d.drops == unsigned(d.idle) && d.stops == 1);
    }
    {
        Device d;
        d.startDma();
        d.dmaSmmuPinRetained = true;
        d.fallbackToBitbang("wake-rebind");
        assert(!d.geniDmaActive && !d.dmaSeClocked && !d.dmaPins && d.stops == 1);
        d.releaseDma();
        assert(!d.detaches && !d.drops && d.stops == 1);
    }
    // Idle debug bits alone cannot acknowledge reset of either DMA channel.
    for (unsigned done = 0; done < 4; ++done) {
        using namespace erhaitouch::genispi;
        uint64_t tick = 0;
        uint32_t tx = kDmaResetDone, rx = kDmaResetDone; // stale from last use
        const bool ok = dmaQuiesce([&](uint32_t reg) -> uint32_t {
            return reg == kDmaTxIrqStat ? tx : reg == kDmaRxIrqStat ? rx : 0;
        }, [&](uint32_t reg, uint32_t value) {
            if (reg == kDmaTxIrqClr) tx &= ~value;
            if (reg == kDmaRxIrqClr) rx &= ~value;
            if (reg == kDmaTxFsmRst && (done & 1)) tx |= kDmaResetDone;
            if (reg == kDmaRxFsmRst && (done & 2)) rx |= kDmaResetDone;
        }, [&]() { return tick; }, [&](uint32_t us) { tick += us; }, 2u);
        assert(ok == (done == 3));
    }
    for (unsigned i = 0; i < 3; ++i) {
        Device d;
        d.mapped = i != 0;
        d.bound = i != 1;
        d.clock = i != 2;
        d.startDma();
        assert(!d.geniDmaActive && !d.dmaPins && d.drops == 1);
        assert(!strcmp(d.mode, "bitbang-fallback"));
    }
    for (unsigned i = 0; i < 3; ++i) {
        Device d;
        d.startDma();
        assert(d.geniDmaActive && d.dmaPins && !strcmp(d.mode, "geni-se4-dma"));
        d.idle = i != 0;
        d.detach = i != 1;
        assert(d.loadController(&fw));
        assert(!d.geniDmaActive && !d.dmaPins && d.loads == 2 && d.stops == 1);
        assert(d.detaches == unsigned(d.idle) && d.drops == unsigned(d.idle && d.detach));
        if (!d.drops) {
            assert(d.dmaSmmuPinRetained);
            d.releaseDma();
            assert(!d.drops && d.stops == 1);
        }
    }
    for (unsigned i = 0; i < 2; ++i) {
        Device d;
        d.startDma();
        d.sleep = i == 0;
        d.stopping = i == 1;
        assert(!d.loadController(&fw) && d.loads == 1);
        d.releaseDma();
        assert(d.stops == 1 && d.detaches == 1 && d.drops == 1);
    }
    puts("PASS touch DMA lifecycle: TX/RX reset, retained mappings, cancel, GPIO reload and sleep/stop");
}
