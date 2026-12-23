// SPDX-License-Identifier: BSD-2-Clause-Patent
// Y700 Gen 4 (TB322FU) seamless DFPS (60 / 90 / 120 / 165 Hz) hardware switcher for Sm8750Dpu.
// Compiled freestanding for arm64e with zero C++ virtual calls (all IOKit calls are direct symbols).
#include <stdint.h>
#include "refresh_table.h"

namespace {

using IOReturn = int32_t;
constexpr IOReturn kIOReturnSuccess = 0;
constexpr IOReturn kIOReturnBadArgument = static_cast<IOReturn>(0xe00002c2u);
constexpr IOReturn kIOReturnNoMemory = static_cast<IOReturn>(0xe00002bdu);
constexpr IOReturn kIOReturnNotReady = static_cast<IOReturn>(0xe00002d8u);

// kIOMapAnywhere (0x00000001) | kIOMapInhibitCache (0x00000400)
constexpr uint32_t kMapUncached = 0x401u;

// Physical addresses (DpuHw.h)
constexpr uint64_t kDispCcGdscPage = 0x0af09000ull; // MDSS GDSC at +0x000 (0x0af00000 + 0x9000)
constexpr uint64_t kCtl0Pa = 0x0ae16000ull;         // kMdp (0x0ae01000) + kCtlBase (0x15000)
constexpr uint64_t kIntf1Pa = 0x0ae36000ull;        // kMdp + 0x34000 + 1*0x1000
constexpr uint64_t kIntf2Pa = 0x0ae37000ull;        // kMdp + 0x34000 + 2*0x1000
constexpr uint64_t kDsi0Pa = 0x0ae94000ull;
constexpr uint64_t kDsi1Pa = 0x0ae96000ull;

// CTL0 offsets
constexpr uint32_t kCtlFlush = 0x018u;
constexpr uint32_t kCtlIntfFlush = 0x110u;
constexpr uint32_t kCtlPeriphFlush = 0x128u;
constexpr uint32_t kIntf12Mask = 0x6u;              // (1 << 1) | (1 << 2)
constexpr uint32_t kCtlFlushIntfPeriph = (1u << 31) | (1u << 30);

// INTF offsets
constexpr uint32_t kIntfEn = 0x000u;
constexpr uint32_t kIntfConfig = 0x004u;
constexpr uint32_t kIntfHsyncCtl = 0x008u;
constexpr uint32_t kIntfVsyncPeriod = 0x00cu;
constexpr uint32_t kIntfVsyncWidth = 0x014u;
constexpr uint32_t kIntfDispVStart = 0x01cu;
constexpr uint32_t kIntfDispVEnd = 0x024u;
constexpr uint32_t kIntfFrameCount = 0x0acu;
constexpr uint32_t kIntfLineCount = 0x0b0u;
constexpr uint32_t kIntfProgFetch = 0x170u;

// DSI 6G offsets (verified against msm_drm.ko dsi_ctrl_hw_cmn_set_video_timing / set_timing_db)
constexpr uint32_t kDsiCtrl = 0x004u;
constexpr uint32_t kDsiActiveH = 0x024u;
constexpr uint32_t kDsiActiveV = 0x028u;
constexpr uint32_t kDsiTotal = 0x02cu;
constexpr uint32_t kDsiActiveHsync = 0x030u;
constexpr uint32_t kDsiVsyncHpos = 0x034u;
constexpr uint32_t kDsiVsyncVpos = 0x038u;
constexpr uint32_t kDsiTimingFlush = 0x1e4u;
constexpr uint32_t kDsiTimingDbMode = 0x1e8u;

extern "C" {
void IOLog(const char *fmt, ...);
void IODelay(unsigned us);
void IOSleep(unsigned ms);
void IOLockLock(void *lock);
void IOLockUnlock(void *lock);
uint64_t mach_absolute_time(void);
void absolutetime_to_nanoseconds(uint64_t abs, uint64_t *ns);

bool dpuVsyncFunction(const void *name, void *p1, IOReturn *result)
    __asm__("__ZN9sm8750dpu13vsyncFunctionEPK8OSSymbolPvPi");
void *dpuFlipTransactionLock(void)
    __asm__("__ZN9sm8750dpu19flipTransactionLockEv");
bool osSymbolIsEqualTo(const void *sym, const char *cstr)
    __asm__("__ZNK8OSSymbol9isEqualToEPKc");
void *ioDeviceMemoryWithRange(uint64_t address, uint64_t length)
    __asm__("__ZN14IODeviceMemory9withRangeEyy");
void *ioMemoryDescriptorMap(void *md, uint32_t options)
    __asm__("__ZN18IOMemoryDescriptor3mapEj");
uintptr_t ioMemoryMapGetVirtualAddress(void *map)
    __asm__("__ZN11IOMemoryMap17getVirtualAddressEv");
void osObjectRelease(void *obj)
    __asm__("__ZNK8OSObject7releaseEv");
}

#ifdef Y700_REFRESH_HOST_TEST
inline uint32_t rd32(uintptr_t addr) { return *reinterpret_cast<uint32_t *>(addr); }
inline void wr32(uintptr_t addr, uint32_t v) { *reinterpret_cast<uint32_t *>(addr) = v; }
inline void dsb() {}
#else
inline uint32_t rd32(uintptr_t addr) {
    uint32_t v;
    __asm__ volatile("ldr %w0, [%1]" : "=r"(v) : "r"(addr) : "memory");
    return v;
}

inline void wr32(uintptr_t addr, uint32_t v) {
    __asm__ volatile("str %w0, [%1]" : : "r"(v), "r"(addr) : "memory");
}

inline void dsb() {
    __asm__ volatile("dsb sy" : : : "memory");
}
#endif

uint64_t nowUs() {
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns / 1000ull;
}

uintptr_t mapPage(uint64_t pa) {
    void *dm = ioDeviceMemoryWithRange(pa, 0x1000ull);
    if (!dm) return 0;
    void *map = ioMemoryDescriptorMap(dm, kMapUncached);
    osObjectRelease(dm);
    if (!map) return 0;
    // Intentionally keep mapping resident for the boot (6 pages total).
    return ioMemoryMapGetVirtualAddress(map);
}

struct Regs {
    uintptr_t gdsc;
    uintptr_t ctl0;
    uintptr_t intf[2];
    uintptr_t dsi[2];
    bool mapped;
    uint32_t currentHz;
};

Regs gRegs = {0, 0, {0, 0}, {0, 0}, false, y700refresh::kDefaultRefreshHz};

bool ensureMapped() {
    if (gRegs.mapped) return true;
    gRegs.gdsc = mapPage(kDispCcGdscPage);
    gRegs.ctl0 = mapPage(kCtl0Pa);
    gRegs.intf[0] = mapPage(kIntf1Pa);
    gRegs.intf[1] = mapPage(kIntf2Pa);
    gRegs.dsi[0] = mapPage(kDsi0Pa);
    gRegs.dsi[1] = mapPage(kDsi1Pa);
    if (!gRegs.gdsc || !gRegs.ctl0 || !gRegs.intf[0] || !gRegs.intf[1] || !gRegs.dsi[0] || !gRegs.dsi[1]) {
        IOLog("Y700RefreshDPU: failed to map MMIO pages\n");
        return false;
    }
    gRegs.mapped = true;
    return true;
}

IOReturn applyRefreshHz(uint32_t hz) {
    const y700refresh::HardwareMode *m = y700refresh::findByHz(hz);
    if (!m) {
        IOLog("Y700RefreshDPU: unsupported refresh %u Hz\n", hz);
        return kIOReturnBadArgument;
    }
    void *lock = dpuFlipTransactionLock();
    if (!lock) return kIOReturnNoMemory;

    IOLockLock(lock);
    if (!ensureMapped()) {
        IOLockUnlock(lock);
        return kIOReturnNoMemory;
    }

    // Verify display clocks/power and timing engines are active before any MDSS write.
    const uint32_t gdsc = rd32(gRegs.gdsc);
    if (!(gdsc & 0x80000000u)) {
        IOLockUnlock(lock);
        IOLog("Y700RefreshDPU: MDSS GDSC off (%08x), skipping %u Hz\n", gdsc, hz);
        return kIOReturnNotReady;
    }
    const uint32_t en0 = rd32(gRegs.intf[0] + kIntfEn);
    const uint32_t en1 = rd32(gRegs.intf[1] + kIntfEn);
    const uint32_t dsi0Ctrl = rd32(gRegs.dsi[0] + kDsiCtrl);
    const uint32_t dsi1Ctrl = rd32(gRegs.dsi[1] + kDsiCtrl);
    if (!(en0 & 1u) || !(en1 & 1u) || !(dsi0Ctrl & 1u) || !(dsi1Ctrl & 1u)) {
        IOLockUnlock(lock);
        IOLog("Y700RefreshDPU: engine not active (intf %x/%x dsi %x/%x)\n", en0, en1, dsi0Ctrl, dsi1Ctrl);
        return kIOReturnNotReady;
    }

    const uint64_t t0 = nowUs();

    // 1. Drain any pending CTL0 flush (up to 25 ms).
    for (unsigned i = 0; i < 125; ++i) {
        if (!(rd32(gRegs.ctl0 + kCtlFlush) & 0xffffffffu)) break;
        IODelay(200);
    }
    if (rd32(gRegs.ctl0 + kCtlFlush)) {
        IOLockUnlock(lock);
        IOLog("Y700RefreshDPU: previous flush pending, skipping %u Hz\n", hz);
        return kIOReturnNotReady;
    }
    auto matches = [&](unsigned i) {
        return rd32(gRegs.intf[i] + kIntfVsyncPeriod) == m->intfVsyncPeriod() &&
               rd32(gRegs.dsi[i] + kDsiTotal) == m->dsiTotal();
    };
    if (matches(0) && matches(1)) {
        gRegs.currentHz = hz;
        IOLockUnlock(lock);
        return kIOReturnSuccess;
    }

    // 2. Wait for a safe active-scanout window (lines 120..2500) so all DSI + INTF writes
    //    complete well before VFP/VSync (avoiding mid-blanking races). Bounded at 20 ms.
    const uint32_t startLine = rd32(gRegs.intf[0] + kIntfLineCount);
    uint32_t curLine = startLine;
    for (unsigned i = 0; i < 400; ++i) {
        curLine = rd32(gRegs.intf[0] + kIntfLineCount);
        if (curLine >= 120u && curLine <= 2500u) break;
        IODelay(50);
    }
    if (curLine < 120u || curLine > 2500u) {
        IOLockUnlock(lock);
        IOLog("Y700RefreshDPU: missed scanout window, skipping %u Hz\n", hz);
        return kIOReturnNotReady;
    }

    // 3. Program DSI0 & DSI1 double-buffered video timing shadow (matches msm_drm.ko
    //    dsi_ctrl_async_timing_update -> dsi_ctrl_hw_cmn_set_timing_db(1) + set_video_timing).
    const uint32_t dsiActV = m->dsiActiveV();
    const uint32_t dsiTot = m->dsiTotal();
    for (unsigned i = 0; i < 2; ++i) {
        const uintptr_t dsi = gRegs.dsi[i];
        wr32(dsi + kDsiTimingDbMode, 1u);
        dsb();
        wr32(dsi + kDsiActiveH, y700refresh::kDsiActiveH);
        wr32(dsi + kDsiActiveV, dsiActV);
        wr32(dsi + kDsiTotal, dsiTot);
        wr32(dsi + kDsiActiveHsync, y700refresh::kDsiActiveHsync);
        wr32(dsi + kDsiVsyncHpos, y700refresh::kDsiVsyncHpos);
        wr32(dsi + kDsiVsyncVpos, y700refresh::kDsiVsyncVpos);
        wr32(dsi + kDsiTimingFlush, 1u);
        dsb();
    }

    // 4. Program INTF1 & INTF2 timing registers + programmable fetch start.
    const uint32_t hsyncCtl = m->intfHsyncCtl();
    const uint32_t vsyncPeriod = m->intfVsyncPeriod();
    const uint32_t vsyncWidth = m->intfVsyncWidth();
    const uint32_t dispVStart = m->intfDispVStart();
    const uint32_t dispVEnd = m->intfDispVEnd();
    const uint32_t progFetch = m->intfProgFetch();
    for (unsigned i = 0; i < 2; ++i) {
        const uintptr_t intf = gRegs.intf[i];
        wr32(intf + kIntfHsyncCtl, hsyncCtl);
        wr32(intf + kIntfVsyncPeriod, vsyncPeriod);
        wr32(intf + kIntfVsyncWidth, vsyncWidth);
        wr32(intf + kIntfDispVStart, dispVStart);
        wr32(intf + kIntfDispVEnd, dispVEnd);
        wr32(intf + kIntfProgFetch, progFetch);
        const uint32_t cfg = rd32(intf + kIntfConfig);
        if (!(cfg & 0x80000000u)) wr32(intf + kIntfConfig, cfg | 0x80000000u);
    }
    dsb();

    // 5. Trigger CTL0 INTF + PERIPH flush atomically (ctl_hw_flush_cfg_tbl_v1: bits 31 & 30).
    const uint32_t frameBefore = rd32(gRegs.intf[0] + kIntfFrameCount);
    wr32(gRegs.ctl0 + kCtlIntfFlush, kIntf12Mask);
    wr32(gRegs.ctl0 + kCtlPeriphFlush, kIntf12Mask);
    dsb();
    wr32(gRegs.ctl0 + kCtlFlush, kCtlFlushIntfPeriph);
    dsb();

    // 6. Wait for CTL0 flush bits 31|30 to clear at the next VSync (up to 40 ms).
    bool latched = false;
    for (unsigned i = 0; i < 200; ++i) {
        if (!(rd32(gRegs.ctl0 + kCtlFlush) & kCtlFlushIntfPeriph)) {
            latched = true;
            break;
        }
        IODelay(200);
    }

    // 7. Ensure at least one VSync edge has passed before clearing DSI_VIDEO_TIMING_DB_MODE
    //    (mirrors msm_drm.ko dsi_conn_post_kickoff -> dsi_ctrl_timing_db_update(false)).
    uint32_t frameAfter = rd32(gRegs.intf[0] + kIntfFrameCount);
    // At 60 Hz the next edge can be 16.7 ms away. Do not add a second
    // wait after a failed 40 ms flush.
    for (unsigned i = 0; latched && i < 80 && frameAfter == frameBefore; ++i) {
        IODelay(250);
        frameAfter = rd32(gRegs.intf[0] + kIntfFrameCount);
    }
    IODelay(500);
    wr32(gRegs.dsi[0] + kDsiTimingDbMode, 0u);
    wr32(gRegs.dsi[1] + kDsiTimingDbMode, 0u);
    dsb();

    const uint32_t rbPeriod = rd32(gRegs.intf[0] + kIntfVsyncPeriod);
    const uint32_t rbDsiTot = rd32(gRegs.dsi[0] + kDsiTotal);
    const uint32_t elapsedUs = static_cast<uint32_t>(nowUs() - t0);
    const bool confirmed = latched && frameAfter != frameBefore && matches(0) && matches(1);
    if (confirmed) gRegs.currentHz = hz;

    IOLockUnlock(lock);

    IOLog("Y700RefreshDPU: %u Hz latched=%u %u us line=%u frame=%u->%u period=%08x dsi=%08x pfetch=%08x\n",
          hz, unsigned(latched), elapsedUs, curLine, frameBefore, frameAfter, rbPeriod, rbDsiTot, progFetch);
    return confirmed ? kIOReturnSuccess : kIOReturnNotReady;
}

} // namespace

// Hook replacing Sm8750Dpu::callPlatformFunction's call to sm8750dpu::vsyncFunction (PC 0xb48).
extern "C" bool y700_dpu_vsync_or_refresh(const void *name, void *p1, IOReturn *result) {
    if (name && osSymbolIsEqualTo(name, "Sm8750DpuSetRefreshHz")) {
        const uint32_t hz = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p1));
        *result = applyRefreshHz(hz);
        return true;
    }
    return dpuVsyncFunction(name, p1, result);
}
