# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Add bounded, double-buffered UBWC to the generated external driver only."""
from pathlib import Path
import runpy
import os
import shutil
import subprocess as sp
import sys
from display import GOP, HERE, ROOT, band_pool, once, span


def service(s):
    s = once(s, '    bool draining=false;', '    bool draining=false;\n#include "DpDrain.inc"')
    s = once(s, 'unsigned attempt, erhaidpext::Timing choice) {',
             'unsigned attempt, erhaidpext::Timing choice, bool stopped) {')
    s = once(s, 'dock.shared && y700_dp_current();', 'dock.shared && y700dock::loans.available() && y700_dp_current();')
    s = once(s, '        if (draining || !enable', '        if (enable && generation!=__atomic_load_n(&epoch,__ATOMIC_ACQUIRE)) return false;\n        if (draining || !enable')
    s = once(s, 'else if (reset && retain) {', 'else if (reset && retain && !stopped) {')
    s = once(s, 'if (!stopVideo()) {draining=true; return true;}',
             'if (!stopVideo()) {draining=true; cleanup=Cleanup::mute; return true;}')
    s = once(s, 'if (!dock.open(p) || !dock.shared) {drop(); return true;}',
             'if (!dock.open(p) || !dock.shared) {if (!bridge.sameConnection()) return false; if (!drop()) cleanup=Cleanup::close; return true;}')
    s = once(s, 'if (!lease.current(p) || !bridge.sameConnection()) {',
             'const bool leased=lease.current(p);\n        if (!bridge.sameConnection()) return false;\n        if (!leased) {')
    s = once(s, 'if (retrain && !stopVideo(true)) {',
             'if (retrain && !stopped && !stopVideo(true)) {\n            cleanup=Cleanup::retime;')
    s = once(s, 'if (!dock.prepare(p)) {\n                drop();',
             '''if (!bridge.sameConnection()) return false;
            if (!dock.prepare(p)) {
                if (!bridge.sameConnection()) return false;
                if (!drop()) cleanup=Cleanup::close;''')
    s = once(s, 'if (!stopVideo()) draining=true;', 'if (!stopVideo()) {draining=true; cleanup=Cleanup::mute;}')
    s = once(s, 'if ((choice.id || dock.shared) && valid)',
             'if ((choice.id && valid) || (dock.shared && y700dock::loans.available() && y700_dp_current()))')
    s = once(s, 'if (!stopVideo(choice.id!=0)) draining=true;\n            } else drop();',
             '''if (!stopVideo(valid && choice.id)) { draining=true; cleanup=valid ? Cleanup::video : Cleanup::mute; }
            } else if (!drop() && valid) cleanup=Cleanup::close;''')
    s = span(s, '#ifdef Y700_DOCK_SLEEP\n            auto choice=', '            s->reports.irq =',
             '            auto choice=s->menu.begin(state.reset || !ready || !awake);\n')
    s = span(s, '            bool again = s->process(', '#ifdef Y700_DOCK_SLEEP\n            if (!docked',
             '''            bool fallback=false;
            const bool again=s->runModes(state,ready && awake,generation,attempt,choice,previous,fallback);
''')
    s = span(s, '#ifdef Y700_DOCK_SLEEP\n            // A wake may have coalesced',
             '            const auto old=s->menu.live.activeId;', '''            // A wake may have arrived during a sleep drain.
            if (ack && s->awake && !s->draining) s->signal();
            const bool current=generation==__atomic_load_n(&s->epoch,__ATOMIC_ACQUIRE);
            if (!current) s->next={};
''')
    s = once(s, '            s->menu.finish(s->next,', '''            if (current && choice.id && s->cleanup!=Cleanup::none)
                s->menu.requested=choice;
            else s->menu.finish(s->next,''')
    s = once(s, '            if (!s->pending) {', '            if (!s->pending && !s->draining) {')
    if os.environ.get('Y700_TM03'):
        # The framebuffer poll also registers the client and advances retry ticks.
        # A mode read must do neither, even when HPD changed between polls.
        poll = '        if (name && name->isEqualTo("Y700DpFramebuffer")) {'
        s = once(s, poll, '''        if (name && name->isEqualTo("Y700DpModeActive")) {
            const auto id=reinterpret_cast<uintptr_t>(a), serial=reinterpret_cast<uintptr_t>(b);
            if (!id || !serial || id>UINT32_MAX || serial>UINT32_MAX || c || d) return kIOReturnBadArgument;
            if (y700_dp_current()!=1) return kIOReturnNotReady; // FSA may sleep outside the service lock
            IOLockLock(lock);
            Sm8750PortEvent latest{};
            const bool ok=ready && awake && !pending && !reports.reset && y700dp::route(reports.port) &&
                          !menu.changing() && __atomic_load_n(&online,__ATOMIC_ACQUIRE) &&
                          menu.live.generation==serial && menu.live.activeId==id && menu.live.find(uint32_t(id)) &&
                          y700_dp_snapshot(&latest)==1 && latest.sequence==reports.sequence;
            IOLockUnlock(lock);
            return ok ? kIOReturnSuccess : kIOReturnNotReady;
        }
''' + poll)
        s = '#ifdef Y700_DOCK_SLEEP\n#include "DockInputs.h"\n#endif\n'+s
        s = once(s, 'if (docked) s->setProperty("Y700DPSleepGuard", kOSBooleanTrue);',
                 '''if (docked) {
                y700_dock_activity(DockDisplay,true);
                s->setProperty("Y700DPSleepGuard", kOSBooleanTrue);
            }''')
        s = span(s, '#ifdef Y700_DOCK_SLEEP\n            if (!docked', '            // A wake may have arrived',
                 '''            IOLockLock(s->lock);
#ifdef Y700_DOCK_SLEEP
            // A detach can become obsolete even before its replacement
            // callback arrives. Keep both guards through the next pass.
            if (!docked && s->refreshPort()) s->signal();
            const bool detached=!docked && !s->draining && !s->lease.lanes && !s->dock.shared &&
                                s->reports.sequence==state.sequence;
#endif
''')
        unlock = '            IOLockUnlock(s->lock);\n            IOLockUnlock(s->scanLock);'
        s = once(s, unlock, '''#ifdef Y700_DOCK_SLEEP
            // Commit both guards before record() accepts another cable.
            if (current && detached) {
                s->setProperty("Y700DPSleepGuard", kOSBooleanFalse);
                y700_dock_activity(DockDisplay,false,state.sequence);
            }
#endif
'''+unlock)
    s = once(s, '"Sm8750DpExtFlip"', '"Sm8750DpExtFrame"')
    s = once(s, 'flip ? !erhaidpext::frame(address)', 'flip ? !b || (address && !erhaidpext::frame(address))')
    # The original menu permits a vblank gate on single-buffer rasters.
    # Address zero asks the scanout service to select its own mapped slot.
    s = once(s, 'menu.permit(uint32_t(serial),uint32_t(id),flip)',
             'menu.permit(uint32_t(serial),uint32_t(id),flip && address != 0)')
    return once(s, 'sm8750dpout::flipTo(uint32_t(address),us)',
                'sm8750dpout::present(uint32_t(address),*static_cast<y700frame::Present *>(b))')


def bridge(s):
    # Some failed starts own a scanout even though fStreamOn is false.
    # Do not drop its clocks or issue MMIO through a suspended parent.
    s = span(s, 'void DpBridge::stopStream()', '        if (fDsc.source) {', '''inline bool DpBridge::restoreReady()
{
    if ((fGatesOwned || fQmpPowered) && (!fMapped || !y700dp::clockAccessible(rd(fGcc,y700dp::kGccDisplayAhb)))) return false;
    if (!fQmpPowered) return true;
    const auto domain=rd(fGcc,kHwGccUsb3PhyGdsc), cfg=rd(fGcc,kHwGccUsb3PhyGdsc+sm8750hw::kGdscCfgOff);
    const auto ref=rd(fTcsr,kHwTcsrUsb3ClkRef&4095);
    return domain!=~0u && (domain&sm8750hw::kGdscPwrOn) && !(domain&sm8750hw::kGdscSwCollapse) &&
           cfg!=~0u && (cfg&sm8750hw::kGdscPowerUpComplete) && ref!=~0u && (ref&1) &&
           (rd(fGcc,kHwGccUsb3PhyAux)&0x80000001u)==1 && (rd(fGcc,kHwGccUsb3PhyComAux)&0x80000001u)==1;
}
inline bool DpBridge::stopOutput()
{
    const bool owned=sm8750dpout::active();
    const bool video=owned || fStreamOn || fDsc.source;
    const bool aux=fLinkClocksOn || fDsc.fec; // link reset also restores AUX
    if (!restoreReady()) return false;
    if (!video && !aux && !fPixelClockOn) return true;
    if (!fDp || !displayReady() || (video && !clocked()) ||
        (aux && (!fAuxClocksOn || !y700dp::clockAccessible(rd(fDispCc,kCcDpAux))))) return false;
    if (owned) sm8750dpout::stop();
    return !sm8750dpout::active();
}

void DpBridge::stopStream()
{
    fStopPending=true;
    if (!stopOutput()) return;
    if (fDsc.fec) {
''')
    s = once(s, '        fStopPending=false;\n    }', '    }\n    fStopPending=false;')
    s = once(s, '        live("powerdown");', '        live("powerdown");\n        if (!restoreReady()) {fStopPending=true; return;}')
    s = once(s, 'if (fStreamOn || fStopPending) stopStream();',
             'if (fStreamOn || fStopPending || sm8750dpout::active()) stopStream();')
    s = once(s, '    sm8750dpout::stop();\n    if (sm8750dpout::active() ||',
             '    if (fStopPending || !stopOutput() ||')
    if os.environ.get('Y700_TM03'):
        s = once(s,'sm8750dpout::start(timing,compressed)', 'sm8750dpout::start(timing,compressed,fEpoch,fTicket)')
    for point in ('stream-send','stream-ready'):
        mark = f'    live("{point}");'
        s = once(s, mark, mark+'\n    if (!y700_dp_current() || !sameConnection()) return false;')
    return once(s, '        (void)fHotplug.hpd(fIo, false, false, 0);\n        powerDown();',
                '''        const bool active=fHotplug.status()==DpHotplugStatus::Active;
        (void)fHotplug.hpd(fIo, false, false, 0);
        if (active && fStopPending) return; // disconnect already attempted stopStream
        powerDown();''')


TICKET = ',const uint32_t *epoch,uint32_t ticket'


def admission(s):
    # An owned DSC pair must always have a stop path. Settle the display
    # vote before writing the first encoder register, then recheck the lease.
    start = 'bool startLocked(const IntfTiming &t,bool compressed)'
    first = s.index('    // Refuse a CTL1/INTF0', s.index(start))
    end = s.index('    if (compressed && (!t.dual', first)
    checks = s[first:end]
    s = once(s, checks, '    if (!readyForStart(t)) return false;\n')
    s = once(s, start, '''bool readyForStart(const IntfTiming &t)
{
    if (!y700_dp_current() || mmioRd(kCtl1+kCtlFlush) ||
        (!t.dual && (mmioRd(kCtl1+kCtlIntfMaster) || mmioRd(kCtl1+kDscActive) ||
                     mmioRd(kCtl1+kMergeActive)))) return false;
''' + checks + '''    return true;
}

''' + start)
    if os.environ.get('Y700_TM03'):
        for decl in (start, 'bool start(const sm8750dp::DpExternalTiming &timing,bool compressed)'):
            s = once(s, decl, decl[:-1]+TICKET+')')
        s = once(s, 'startLocked(t,compressed)', 'startLocked(t,compressed,epoch,ticket)')
        s = once(s, '    if (compressed && (!t.dual || t.packed() || !gPair.enable())) {',
                 '''    if (!y700_bw_dp(t.width,t.vTotal,t.refreshHz)) return false;
    auto current=[&] {return epoch && __atomic_load_n(epoch,__ATOMIC_ACQUIRE)==ticket;};
    if (!current() || !readyForStart(t) || (compressed && (!t.dual || t.packed() || !gPair.enable(epoch,ticket))) ||
        !current()) {''')
        s = once(s, '& 1u) || !y700_dp_current()) {', '& 1u) || !y700_dp_current() || !current()) {')
        s = once(s, '            disarmLocked();\n        }\n        return false;',
                 '''            disarmLocked();
        } else {
            y700_bw_dp(0,0,0);
        }
        return false;''')
    return s


def output(s):
    s = admission(s)
    if os.environ.get('Y700_TM03'):
        s = '#define Y700_TM03 1\n#include "Bandwidth.h"\n' + s
        s = once(s, '&& (mmioRd(kIntf0 + kIntfEn) & 1u);', '&& intfEnabled();')
        s = once(s, '|| !(mmioRd(kIntf0 + kIntfEn) & 1u) ||', '|| !intfEnabled() ||')
    s = once(s, '#include "Transport.h"', '#include "Transport.h"\n#include "DpuUbwc.h"')
    s = once(s, 'IODeviceMemory::withRange(kMdp, kMdpBytes)', 'IODeviceMemory::withRange(kMdp-0x1000, kMdpBytes+0x1000)')
    s = once(s, '    gMdp = va;', '    gMdp = va+0x1000;')
    s = once(s, '#include "Encoder.inc"', '''uint32_t mdssRead(uint32_t offset)
{
    const uintptr_t addr = reinterpret_cast<uintptr_t>(gMdp)-0x1000+offset;
    uint32_t value;
    __asm__ volatile("ldr %w0, [%1]\\n\\tdsb ld" : "=r"(value) : "r"(addr) : "memory");
    return value;
}

// Only map after the GOP validated the board layout and sent a tiled frame.
IOMemoryMap *gStores = nullptr;
uint8_t *frameStores()
{
    using namespace erhaidpext;
    if (gStores) return reinterpret_cast<uint8_t *>(gStores->getVirtualAddress());
    auto *mem = IODeviceMemory::withRange(kFramebufferPhys,kMappingBytes);
    if (!mem) return nullptr;
    auto *map = mem->createMappingInTask(kernel_task,0,kIOMapAnywhere | kIOMapWriteCombineCache);
    mem->release();
    if (!map) return nullptr;
    auto *bytes = reinterpret_cast<uint8_t *>(map->getVirtualAddress());
    if (!bytes || map->getLength() < kMappingBytes) {
        map->release();
        return nullptr;
    }
    gStores = map;
    return bytes;
}
void retireStores()
{
    if (!gStores) return;
    // INTF0 stopped. A new mode must never interpret old flags as pixels.
    bzero(frameStores(),erhaidpext::kMappingBytes);
    __asm__ volatile("dsb sy" ::: "memory");
    gStores->release();
    gStores = nullptr;
}

#include "Encoder.inc"''')
    s = once(s, 'bool disarmLocked()', '''bool runningLocked();
#include "Dma.inc"

bool beginClear()''')
    s = once(s, '    gStarted = false;\n    mmioWr(kIntf0 + kIntfEn, 0);',
             '''    // Let the previous transfer finish with the timing engine
    // still running. A new FLUSH could hide a pending cursor bit.
    if (mmioRd(kCtl1+kCtlFlush) ||
        (mmioRd(kCtl1+kDscActive) & ~(gPair.owned ? kPair : 0u)) ||
        (mmioRd(kCtl1+kMergeActive) & ~(gTiming.dual && !gPair.owned ? kMerge2Bit : 0u)))
        return false;
    mmioWr(kIntf0 + kIntfEn, 0);''')
    s = once(s, '    const bool dual=gTiming.dual;\n    for (unsigned i=0;', '''    const bool dual=gTiming.dual;
    if (gScan.cursor || gScan.nextCursor) {
        for (unsigned i=0; i<(dual?2u:1u); ++i) {
            const uint32_t stage = (i?kLm5:kLm4)+lmStage(1);
            mmioWr(stage+kLmFgSrcSel,kNoSource);
            mmioWr(stage+kLmBlendOp,0);
            mmioWr(stage+kLmConstAlpha,0);
        }
    }
    for (unsigned i=0;''')
    s = span(s, '    for (unsigned i = 0; i < 200; ++i) {   // best effort:',
             '    gPair.owned=false;', '''    return true;
}

bool disarmLocked()
{
    gStarted=false;
    const bool issue = gScan.stop==Stop::idle;
    if (issue) {
        if (!beginClear()) return false;
        gScan.stop=Stop::clearing;
        for (unsigned i=0; i<200 && mmioRd(kCtl1+kCtlFlush); ++i) IODelay(100);
    }
    // An acknowledgement may arrive after the wait. Do not reissue it
    // while waiting for CTL1 or for a partially retired SMMU mapping.
    if (mmioRd(kCtl1+kCtlFlush)) {
        if (issue) note("DP stop flush unconfirmed, retaining ownership");
        return false;
    }
    bool lost=false;
    auto active=[&](uint32_t off,uint32_t mask=~0u) {
        const uint32_t value=mmioRd(off);
        if (value==UINT32_MAX) lost=true;
        return value&mask;
    };
    if (active(kIntf0+kIntfEn,1) || active(kIntf0+kIntfStatus,1) ||
        active(kCtl1+kCtlLayerActive) || active(kCtl1+kCtlPipeActive) ||
        active(kCtl1+kCtlFetchActive) || active(kCtl1+kCtlIntfActive) ||
        active(kCtl1+kCtlIntfMaster) || active(kCtl1+kDscActive) ||
        active(kCtl1+kMergeActive) || (gTiming.dual && active(kMerge2+kMergeMode))) {
        if (!lost && gScan.stop==Stop::clearing) gScan.stop=Stop::idle;
        if (gTiming.dual) note("split release unconfirmed; retaining scanout ownership");
        else note("DP single-pipe release unconfirmed, retaining ownership");
        return false;
    }
    gScan.stop=Stop::retiring;
    if (gScan.windows && !y700_dp_windows_retire()) {
        note("DP mapping retirement unconfirmed, retaining ownership");
        return false;
    }
    retireStores();
    gScan = {};
''')
    if os.environ.get('Y700_TM03'):
        s = once(s, '    retireStores();', '    retireStores();\n    y700_bw_dp(0,0,0);')
    s = once(s, '!gTiming.validFrame(gFrontPhys)', '!validFront()')
    s = once(s, 'constexpr uint32_t kIntfCfgActiveH = 1u << 29, kIntfCfgActiveV = 1u << 30, kIntfCfgProgFetch = 1u << 31;',
             '''constexpr uint32_t kIntfCfgActiveH = 1u << 29, kIntfCfgActiveV = 1u << 30, kIntfCfgProgFetch = 1u << 31;
constexpr uint32_t kFetchLines = 24;
constexpr uint32_t kIntfProgFetch = 0x170u;''')
    s = once(s, '    const uint32_t cfg = (mmioRd(kIntf0 + kIntfConfig) & ~kIntfCfgProgFetch) | kIntfCfgActiveH | kIntfCfgActiveV;',
             '''    const uint32_t above = t.vSync + vbp;
    const uint32_t missing = above < kFetchLines ? kFetchLines - above : 0u;
    const uint32_t early = missing < vfp ? missing : vfp;
    if (early) mmioWr(kIntf0 + kIntfProgFetch, (t.vTotal - early) * t.hTotal + 1u);
    const uint32_t cfg = (mmioRd(kIntf0 + kIntfConfig) & ~kIntfCfgProgFetch) |
                         kIntfCfgActiveH | kIntfCfgActiveV | (early ? kIntfCfgProgFetch : 0u);''')
    # The upstream hardware-verified UHD path uses two mixers at one pixel
    # per clock. The I baseline keeps its original 4K timing; only the
    # TurnipMetal external driver gets this decoupling from RGB565 storage.
    s = once(s, 'constexpr uint32_t config2(bool dual) { return kIntfCfg2DataHctl | (dual ? kIntfWide : 0); }',
             '''constexpr uint32_t config2(bool wide) {
    return kIntfCfg2DataHctl | (wide ? kIntfWide : 0);
}
constexpr uint32_t config2(const IntfTiming &t) { return config2(t.wide); }''')
    s = once(s, '    return a.width == b.width && a.height == b.height && a.wireHz == b.wireHz &&\n'
                '           a.dual == b.dual && a.hTotal == b.hTotal && a.hSync == b.hSync && a.hbp == b.hbp && a.hfp == b.hfp &&',
             '    return a.width == b.width && a.height == b.height && a.wireHz == b.wireHz &&\n'
             '           a.wide == b.wide && a.dual == b.dual && a.hTotal == b.hTotal && a.hSync == b.hSync && a.hbp == b.hbp && a.hfp == b.hfp &&')
    s = once(s, '    const uint32_t dataHctl = ((hStart + t.laneWidth() - 1u) << 16) | hStart;   // data window = active width',
             '    const uint32_t dataHctl = ((hStart + t.intfWidth() - 1u) << 16) | hStart;   // data window = active width')
    s = once(s, '    mmioWr(kIntf0 + kIntfConfig2, gPair.owned ? kDscConfig : config2(t.dual));',
             '    mmioWr(kIntf0 + kIntfConfig2, gPair.owned ? kDscConfig : config2(t));')
    s = once(s, '         mmioRd(kIntf0+kIntfConfig2)!=config2(true))) return false;',
             '         mmioRd(kIntf0+kIntfConfig2)!=config2(t))) return false;')
    s = once(s, '         (hEnd << 16) | hStart, compressed ? kDscWindow : ((hStart+t.laneWidth()-1u)<<16)|hStart,\n'
                '         compressed ? kDscConfig : config2(t.dual), t.polarity,\n'
                '         compressed ? "2ppc/DSC4+5" : t.dual ? "2ppc/LM4+5" : "opd-legacy");',
             '         (hEnd << 16) | hStart, compressed ? kDscWindow : ((hStart+t.intfWidth()-1u)<<16)|hStart,\n'
             '         compressed ? kDscConfig : config2(t), t.polarity,\n'
             '         compressed ? "2ppc/DSC4+5" : t.wide ? "2ppc/LM4+5" : t.dual ? "1ppc/LM4+5" : "opd-legacy");')
    return span(s, '// fix6 double buffer: stage DMA0', '// fix6 single-buffer mitigation:', '''bool present(uint32_t addr, y700frame::Present &request)
{
    if (!gLock) return false;
    IOLockLock(gLock);
    const bool ok = presentLocked(addr,request);
    IOLockUnlock(gLock);
    return ok;
}

''')


def modes(s):
    # Origin: yzddmr6/onepluspad-2pro-macos 60575dbde2a063ceee27d477a13265bd31f6b599
    # NativeGopDisplay, Copyright (c) 2026 yzddmr6 and contributors (BSD-2-Clause-Patent).
    # Do not rely on the IOMFB gate in get_block. Publish generation and applied ID together.
    tail = '    void releaseBands();'
    s = once(s, tail, tail + '''
    uint64_t fAppliedMode = 0;
    bool fPublishingRange = false;''')
    setter = '    IOReturn set_digital_out_mode(unsigned int, unsigned int) override;'
    s = once(s, setter, setter + '''
    uint64_t externalMode() const {
        const uint64_t mode = __atomic_load_n(&fAppliedMode, __ATOMIC_ACQUIRE);
        if (!mode || !__atomic_load_n(&fExtOnline, __ATOMIC_ACQUIRE)) return 0;
        // The DP service retains itself for the lifetime of its port callback.
        auto *dp = __atomic_load_n(&fExtDp, __ATOMIC_ACQUIRE);
        if (!dp || dp->callPlatformFunction("Y700DpModeActive", false,
                reinterpret_cast<void *>(uintptr_t(uint32_t(mode))), reinterpret_cast<void *>(uintptr_t(mode >> 32)),
                nullptr, nullptr) != kIOReturnSuccess) return 0;
        return __atomic_load_n(&fExtOnline, __ATOMIC_ACQUIRE) &&
               __atomic_load_n(&fAppliedMode, __ATOMIC_ACQUIRE) == mode ? mode : 0;
    }
#include "ModeBlock.inc"''')
    s = once(s, '    if (fExtDp)\n        return fExtDp;',
             '    if (auto *dp = __atomic_load_n(&fExtDp, __ATOMIC_ACQUIRE)) return dp;')
    s = once(s, '    fExtDp = dp;', '    __atomic_store_n(&fExtDp, dp, __ATOMIC_RELEASE);')
    s = once(s, '    return fExtDp;', '    return dp;')
    s = once(s, '    OSSafeReleaseNULL(fExtDp);', '''    if (auto *dp = __atomic_exchange_n(&fExtDp, nullptr, __ATOMIC_ACQ_REL))
        dp->release();''')
    clear = '__atomic_store_n(&fAppliedMode, 0ull, __ATOMIC_RELEASE);'
    for marker in ('void NativeGopDisplay::stop(IOService *provider)\n{',
                   'IOReturn NativeGopDisplay::stop_hardware_gated()\n{',
                   '    fDpAppliedTiming = 0;'):
        s = once(s, marker, marker + '\n    ' + clear)
    s = once(s, '    if (!online || attach) {', '    if (!online || attach) {\n        ' + clear)
    s = once(s, '        setProperty("DPPlugged", kOSBooleanTrue);\n        hotPlug_notify(1);',
             '''        setProperty("DPPlugged", kOSBooleanTrue);
    }
    __atomic_store_n(&fAppliedMode, (uint64_t(fCatalog.generation) << 32) | fDpAppliedTiming, __ATOMIC_RELEASE);
    if (attach) {
        hotPlug_notify(1);''')

    # Origin: yzddmr6/onepluspad-2pro-macos 856ff18fbb1032872ff6191f08eb87c1c7d98306
    # The family asks for capabilities while constructing the boot and attach dictionaries.
    first = '    get_timing_attributes_gated(reinterpret_cast<IOMFB::RefreshTimingAttributes *>(words), false);'
    s = once(s, first, '    fPublishingRange = true;\n' + first)
    s = once(s, '    if (!iomfbSetDisplayRefreshProperties(this)) {', '''    const bool published = iomfbSetDisplayRefreshProperties(this);
    fPublishingRange = false;
    if (!published) {''')
    s = span(s, '    const bool ok = fExternal && !fixed', '    if (++fTimingAttributeCalls', '''    const auto *active = fCatalog.find(fCatalog.activeId);
    if (!active || active->refreshHz != fRefreshHz) return 0;
    if (fixed || !fPublishingRange) {
        if (!fPlugged || fDpAppliedTiming != active->id || fDpRequestedTiming != active->id ||
            externalMode() != ((uint64_t(fCatalog.generation) << 32) | active->id)) return 0;
    }
    if (!goprefresh::rangeAttributes(fixed ? fRefreshHz : fCatalog.maxHz(),
                                     fixed ? fRefreshHz : fCatalog.minHz(), nsToAbs, words)) return 0;
    if (fixed) {
        // Only a capability ceiling rounds up. A fixed period uses the same floor at both ends.
        words[goprefresh::kMaxFixed] = words[goprefresh::kMinFixed];
        words[goprefresh::kMaxAbs] = words[goprefresh::kMinAbs];
    }
''')
    return s


def display(s):
    # I already moved its work array off the kernel stack. Replace the
    # matching allocation and free only in this final TurnipMetal stage.
    work = '    auto *works = static_cast<BandWork *>(IOMalloc(16 * sizeof(BandWork)));'
    s = band_pool(s, work, '''    constexpr unsigned rectangles = sizeof(plan.rect) / sizeof(plan.rect[0]);
    BandWork blank[rectangles]{};
    BandResult blankResult[rectangles]{};
    auto *works = blank;
    auto *results = blankResult;
    if (!haveBase) {
        // No retained base can repaint these pixels. Run one slice per
        // rectangle inline, sharing the copy thread's rows in sequence.
        workerCount = 1;
        for (unsigned i = 0; i < plan.count; ++i) {
            blank[i].scratch = fRow;
            blank[i].line = fLine;
            blank[i].overlayScratch = fOverlayRow;
        }
    } else {
        auto *bands = reserveBands(plan, workerCount, scaled ? baseRows.width : 0);
        if (!bands) {
            // A retime, static frame or cursor move may have no later swap.
            if (!job.refresh && job.kind == Job::kFull) fPanel.current = false;
            __atomic_store_n(&fUnfinished, job.base != nullptr, __ATOMIC_RELEASE);
            return true;
        }
        works = bands->works;
        results = bands->results;
    }
''')
    s = once(s, 'IOLock *bandLock = bandCount > 1 ?', 'IOLock *bandLock = haveBase && bandCount > 1 ?')
    s = once(s, '    IOFree(works, 16 * sizeof(BandWork));\n', '')
    s = once(s, '#include "Frame.h"', '#include "Frame.h"\n#include "DpFrame.h"')
    s = s.replace('Sm8750DpExtFlip', 'Sm8750DpExtFrame')
    s = once(s, '    bool extFlipPresent();', '''    bool fExtTiled = false;
    y700frame::Present fExtPending{};
    bool extFrameActive(uint32_t,uint32_t) const;
    uint32_t fExtDirect = 0;
    bool extFlipPresent(y700frame::Present, bool *retryCopy = nullptr);
    bool extCompressed(IOSurface *, IOSurface *, const gopcompose::Overlay &, Rect);''')
    s = once(s, '    fExtBack = 1;\n    fExtFlipStreak = 0;', '''    fExtBack = 1;
    fExtTiled = false;
    fExtPending = {};
    PE_parse_boot_argn("ydu", &fExtDirect, sizeof(fExtDirect));
    setProperty("ext-ubwc-direct", 0ULL, 32);
    setProperty("ext-ubwc-frame-bytes", 0ULL, 64);
    setProperty("ext-ubwc-pool-bytes", 0ULL, 64);
    setProperty("ext-ubwc-fault", 0ULL, 32);
    setProperty("ext-ubwc-active", 0ULL, 32);
    setProperty("ext-ubwc-iova", 0ULL, 32);
    fExtFlipStreak = 0;''')
    s = span(s, "// Sm8750Dp's \"Sm8750DpExtFrame\"", '// On the work loop: a job swaps wait for')
    s = once(s, 'void NativeGopDisplay::stopCopies()', '#include "ExtPresent.inc"\n\nvoid NativeGopDisplay::stopCopies()')
    s = once(s, '    // Damage (§5c):', '''    if (fExtPending.poll && !extFlipPresent(fExtPending)) {
        __atomic_store_n(&fUnfinished, true, __ATOMIC_RELEASE);
        return;
    }
    if (base && y700Image(base).tiled()) {
        const bool shown = covered && !scaled && extCompressed(base,cursor,o,onPanel);
        fLinearContent = 0;
        fPanel = {};  // no CPU-readable composition, even for a cursor-only update
        __atomic_store_n(&fUnfinished, !shown, __ATOMIC_RELEASE);
        return;
    }
    // Damage (§5c):''')
    s = once(s, '    if (externalDoubleActive() && copied &&',
             '    if ((externalDoubleActive() || fExtTiled) && copied &&')
    s = once(s, '        if (!extFlipPresent() && forced) {', '''        if (!extFlipPresent({width,height})) {
            fPanel.current = false;
            fLinearContent = 0;''')
    s = once(s, '    if (!fScanoutTarget || !y700copy::scanoutFits', '''    if (fExtPending.poll || (fExtTiled && (!plan.full ||
        (fScanoutTarget == fScanout && !y700window::supported(uint32_t(fVideo.v_width),uint32_t(fVideo.v_height)))))) return true;
    if (!fScanoutTarget || !y700copy::scanoutFits''')
    s = once(s, '    if (!map) {\n        memory->complete();', '''    if (!map || map->getLength() < memory->getLength()) {
        OSSafeReleaseNULL(map);
        memory->complete();''')
    return modes(s) if os.environ.get('Y700_TM03') else s


def prepare(work):
    dp = work/'drivers/soc/dp'
    header = dp/'Sm8750DpBridge.h'
    header.write_text(once(header.read_text(), '    void stopStream();',
                           '    inline bool restoreReady();\n    inline bool stopOutput();\n    void stopStream();'))
    clock = (ROOT/'y700_dp/DockRegisters.inc').read_text()
    (dp/'DockRegisters.inc').write_text(once(clock, 'rd(fDispCc,y700dp::kDisplayMdp));',
        '''rd(fDispCc,y700dp::kDisplayMdp)) &&
           (!fLinkClocksOn || (y700dp::clockAccessible(rd(fDispCc,kCcDpLink)) &&
                               y700dp::clockAccessible(rd(fDispCc,kCcDpLinkIntf)))) &&
           (!fPixelClockOn || y700dp::clockAccessible(rd(fDispCc,kCcDpPixel0)));'''))
    link = dp/'Sm8750DpBridge.cpp'
    link.write_text(bridge(link.read_text()))
    fn = dp/'Sm8750DpOut.h'
    s = once(fn.read_text(), '#include <stdint.h>', '#include <stdint.h>\n#include "DpFrame.h"')
    if os.environ.get('Y700_TM03'):
        s = once(s, 'bool compressed=false);', 'bool compressed'+TICKET+');')
        pair = dp/'Encoder.inc'
        body = once(pair.read_text(), '    bool enable() {', '    bool enable('+TICKET[1:]+') {')
        body = once(body, 'bool write(unsigned off,unsigned value)', 'bool write(unsigned off,unsigned value'+TICKET+')')
        body = once(body, '        owned=true;',
                    '        auto write=[&](unsigned off,unsigned v) {return this->write(off,v,epoch,ticket);};')
        pair.write_text(once(body, '        if (old==~0u) return false;',
            '        if (old==~0u || !epoch || __atomic_load_n(epoch,__ATOMIC_ACQUIRE)!=ticket) return false;\n        owned=true;'))
    fn.write_text(span(s, '// Double buffer (fix6)', '// Single-buffer mitigation',
                       'bool present(uint32_t addr, y700frame::Present &request);\n\n'))
    # Keep the I baseline's DP sources byte-for-byte intact. These copies
    # are used only for the TurnipMetal external driver built in this tree.
    for source, target in (
        (HERE/'DpExtTm03.h', work/GOP.parent/'DpExt.h'),
        (HERE/'SplitPlanTm03.h', dp/'SplitPlan.h'),
        (HERE/'DpOutputPolicyTm03.h', dp/'Y700Dp.h'),
        (HERE/'DpOutputPolicyTm03.h', dp/'Y700Dp.h'),
    ):
        shutil.copyfile(source, target)
    for path, rewrite in [(dp/'Sm8750DpOut.cpp',output), (dp/'Sm8750Dp.cpp',service), (work/GOP,display)]:
        path.write_text(rewrite(path.read_text()))


def test(work):
    import test_dp_stop
    dp = work/'drivers/soc/dp'
    test_dp_stop.bridge(work, dp)
    fixture = runpy.run_path(str(ROOT/'y700_dp/output_test.py'))
    test_dp_stop.interrupt(fixture)
    stubs = fixture['STUBS'] + '''
#include <cstring>
#include <vector>
#include "DpuUbwc.h"
#include "Transport.h"
#include "GopCompose.h"
'''
    body = (dp/'Sm8750DpOut.cpp').read_text()
    tm03 = '#define Y700_TM03 1' in body
    assert tm03 == bool(os.environ.get('Y700_TM03'))
    body = body[body.index('namespace sm8750dpout {'):]
    # The normal fixture reserves DMA1 for wide modes. In this experiment
    # a single-mixer mode can use DMA1 for a cursor. LM5 stays forbidden.
    mmio = once(fixture['MMIO'], 'assert(gTiming.dual);',
                'assert(gTiming.dual || ((gTiming.doubleFrame() || gTiming.width==2560) && off/4096 == kDma1/4096));')
    mmio = 'bool dscGranted = false;\n' + once(mmio, 'assert(secondary ||',
             'assert((dscGranted && off/4096 == 0x82) || (gTiming.dual && off/4096 == 0x28) || secondary ||')
    mmio = 'uint32_t stuckActive = UINT32_MAX;\n' + once(mmio, '    if (!(stuckMerge',
             '    if (off == stuckActive && !v) return;\n    if (!(stuckMerge')
    mmio = once(mmio, '    ++writes;', '''    ++writes;
    if ((off == kDma0+kUbwcError || off == kDma1+kUbwcError) && (v & (1u<<31))) v = 0;''')
    mmio = once(mmio, '    ++writes;', '''    ++writes;
    if (off == kDma0+kSrc0Addr || off == kDma1+kSrc0Addr)
        lastSrc0Order[off == kDma1+kSrc0Addr] = writes;
    if (off == kDma0+kSrcFormat || off == kDma1+kSrcFormat) {
        const int pipe = off == kDma1+kSrcFormat;
        ++formatWrites[pipe];
        if (v & sm8750dpu::ubwc::kFormatFrameUbwc) ++ubwcFormatWrites[pipe];
        lastFormatOrder[pipe] = writes;
    }''')
    mmio = 'static unsigned formatWrites[2], ubwcFormatWrites[2], lastSrc0Order[2], lastFormatOrder[2];\n' + mmio
    mmio += '''
bool layoutReady = true, mapped = false;
std::vector<uint8_t> slots(erhaidpext::kMappingBytes+32,0xa5);
uint8_t *frameStores() { mapped = true; return slots.data()+16; }
void retireStores() {
    if (mapped) memset(slots.data()+16,0,erhaidpext::kMappingBytes);
    mapped = false;
}
uint32_t mdssRead(uint32_t off) {
    for (auto w : sm8750dpu::ubwc::kMdssWords)
        if (w.offset == off) return layoutReady ? w.value : 0;
    assert(false);
    return 0;
}
'''
    body = span(body, '__attribute__((noinline)) uint32_t mmioRd', '#include "Encoder.inc"', mmio)
    if tm03:
        body = once(body, '    if (badLatch && off == badLatch', '''    if (badLatch==kIntf0+kIntfEn && off==badLatch && reg(off)) return UINT32_MAX;
    if (badLatch && off == badLatch''')
        stubs += '''
#define Y700_TM03 1
static bool rejectBw;
static void (*onSettle)();
static unsigned bwWidth, bwHz, bwCalls;
extern "C" bool y700_bw_dp(uint32_t width, uint32_t vt, uint32_t hz) {
    assert((!width && !vt && !hz) || (width && vt && hz));
    ++bwCalls;
    if (width && rejectBw) return false;
    if (width && onSettle) onSettle();
    bwWidth=width; bwHz=hz;
    return true;
}
'''
    # The model uses RAM-backed operations. On a non-ARM host use its real
    # strongest memory fence, only in the test's private include; the staged
    # production Dma.inc retains the actual device DSB SY.
    import platform
    present=(HERE/'ExtPresent.inc').read_text()
    if platform.machine() not in ('arm64','aarch64'):
        # The cached-cursor branch belongs to another included source. Keep
        # its device fence in production; model the RAM boundary in the host fixture only.
        present=once(present, '__asm__ volatile("dsb sy" ::: "memory");',
                     '__atomic_thread_fence(__ATOMIC_SEQ_CST);')
        dma=once((HERE/'Dma.inc').read_text(), '__asm__ volatile("dsb sy" ::: "memory");',
                 '__atomic_thread_fence(__ATOMIC_SEQ_CST);')
        (work/'DmaHost.inc').write_text(dma)
        body=once(body,'#include "Dma.inc"','#include "DmaHost.inc"')
    (work/'ExtPresentTest.inc').write_text(present)
    (work/'dp_model.inc').write_text(stubs+body)
    common = ROOT/'y700-macos/drivers'
    flags = ['-std=c++20', '-O1', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
             '-DY700_TURNIP_DP', '-I', HERE, '-I', dp, '-I', (work/GOP).parent, '-I', work,
             '-I', common/'common/include', '-I', common/'soc/usb/Sm8750Dwc3',
             '-I', ROOT/'y700_usb3/coexist', '-I', ROOT/'y700_usb3', '-I', ROOT/'y700_usb3/dp_audio',
             '-I', ROOT/'y700_dp']
    test_dp_stop.workers(work, dp, flags)
    sp.run([os.environ.get('Y700_HOST_CXX','/usr/bin/clang++'), *flags, '-Wall', '-Wextra', '-Werror',
            '-I', common/'common/policy/Sm8750Policy', ROOT/'y700_dp/test_dock_sleep.cpp',
            '-o', work/'test_dock_sleep'], check=True)
    sp.run([work/'test_dock_sleep'], check=True)
    # The generated bridge in the main tree includes the DSC overlay. Build
    # a separate clean DP tree for the controller model, then overlay only
    # the TurnipMetal headers so the I baseline's own test stays unchanged.
    wide = work/'wide-check'
    wide.mkdir()
    sp.run([sys.executable, '-B', ROOT/'y700_dp/prepare.py', wide], check=True)
    shutil.copyfile(HERE/'DpExtTm03.h', wide/GOP.parent/'DpExt.h')
    shutil.copyfile(HERE/'DockRoute.h', wide/'drivers/soc/dp/DockRoute.h')
    shutil.copyfile(HERE/'DpOutputPolicyTm03.h', wide/'drivers/soc/dp/Y700Dp.h')
    shutil.copyfile(HERE/'SplitPlanTm03.h', wide/'drivers/soc/dp/SplitPlan.h')
    sp.run([sys.executable, '-B', ROOT/'y700_dp/test_wide.py', wide, '--turnip'], check=True)
    for variant in ([], ['-DY700_DOCK_SLEEP']):
        sp.run([os.environ.get('Y700_HOST_CXX','/usr/bin/clang++'), *flags, *variant, HERE/'test_external.cpp', '-o', work/'test_dp'], check=True)
        sp.run([work/'test_dp'], check=True)


if __name__ == '__main__':
    work = Path(sys.argv[1])
    prepare(work)
    test(work)
