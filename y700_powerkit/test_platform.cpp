// SPDX-License-Identifier: BSD-2-Clause-Patent
// Run the staged platform actions with in-memory register pages. No XNU,
// threads, real clocks or device I/O are used.
#include "ScanoutCycle.h"
#include <cassert>
#include <initializer_list>
#include <cstdio>
#include <cstring>
using namespace sm8750dpu;
using namespace sm8750dpu::sleep_scanout;
struct Mapping {
    uint32_t words[0x2000 / 4]{};
    uintptr_t getVirtualAddress() { return reinterpret_cast<uintptr_t>(words); }
};
struct Service {
    bool blocked = false;
    void setProperty(const char *name, unsigned value, unsigned = 0) {
        if (!std::strcmp(name,"Y700ScanoutBlocked")) blocked = value;
    }
};
struct Hardware {
    Mapping gcc, cc, intf;
    Service svc;
    DisplayPolicy policy{true,true,false,false};
    bool bandwidthStopped = false;
    unsigned rejectWake = 0, restoreAttempts = 0, resetLink = 2;
    bool paused = false, collapse = true, powerOK = true, freeze = false, lost = false, stopStuck = false;
    unsigned begins = 0, ends = 0, cold = 0, wakes = 0, probes = 0, irqs = 0;
};
Hardware hw;
Service *gSleepSvc = &hw.svc;
Mapping *gSleepGcc = &hw.gcc, *gSleepDispcc = &hw.cc, *gSleepIntf = &hw.intf;
bool gSleepOn = true, gDisplayOff, gSleepExternalActive, gSleepScanoutStopped, gColdFailed;
unsigned gColdDepth, gWakePending, gColdIo, snap, *gColdSnap=&snap;
constexpr bool kOSBooleanTrue = true, kOSBooleanFalse = false;
y700::Cycle y7Cycle;
State gSleepState;
namespace cold {
    bool interruptsOn(unsigned, unsigned) { ++hw.irqs; return true; }
}
void publishScanout(Service *) {}
void publishY700Ready(Service *) {}
void note(const char *, ...) {}
DisplayPolicy readDisplayPolicy() { return hw.policy; }
bool flipTransactionLock() { return true; }
void flipPanelBegin() { assert(y7Cycle.paused()); ++hw.begins; hw.paused = true; }
void flipPanelEnd(bool paused) { ++hw.ends; hw.paused = paused; }
void sleepProbeEnqueue(unsigned *) { assert(!hw.paused); ++hw.probes; }
#ifdef Y700_TM03
bool y700_bw_sleep(bool stopped) {
    assert(hw.paused && (!stopped || (gSleepScanoutStopped && y7Cycle.dualStop(gSleepState))));
    if (!stopped && ++hw.restoreAttempts <= hw.rejectWake) return false;
    hw.bandwidthStopped = stopped;
    return true;
}
#endif
void coldSleep(unsigned) {
    assert(hw.paused && gSleepScanoutStopped);
#ifdef Y700_TM03
    assert(hw.bandwidthStopped);
#endif
    ++hw.cold;
}
bool coldWake(unsigned, bool *rebuilt, bool bandwidthReady = true) {
    if (!bandwidthReady) return false;
    assert(!hw.bandwidthStopped);
    ++hw.wakes;
    *rebuilt = hw.collapse && hw.powerOK;
    return hw.powerOK;
}
uint32_t &reg(unsigned link, unsigned offset) { return hw.intf.words[(link*kIntfStride+offset)/4]; }
void IODelay(unsigned us) {
    for (unsigned i=0;i<2;++i) {
        bool on = reg(i,kIntfTe) & 1;
        reg(i,kIntfStatus) = hw.lost ? ~0u : unsigned(on || (i && hw.stopStuck));
        if (on && us==kConfirmWindowUs && hw.resetLink==i) reg(i,kIntfFrames)=0;
        else if (on && !(i && hw.freeze)) ++reg(i,kIntfFrames);
    }
}
#include "PlatformActions.inc"

void setup() {
    hw = {};
    y7Cycle = {};
    gSleepState = {};
    gSleepScanoutStopped = gColdFailed = false;
    gColdDepth = 3;
    hw.cc.words[kDispccGdscOff/4]=0x80000000u;
    for (unsigned i=0;i<2;++i)
        reg(i,kIntfTe)=reg(i,kIntfStatus)=reg(i,kIntfCountEn)=1;
}
void checkBlocked() {
    assert(y7Cycle.unsafe && y7Cycle.paused() && hw.paused && gColdFailed && !gColdDepth);
    assert(y7Cycle.cancel(3,gSleepState,false,0,true) && !gSleepScanoutStopped);
    assert(!hw.irqs && !hw.probes && hw.svc.blocked && !gSleepState.stopped);
    sleepScanoutPreSleep();
    sleepScanoutPostResume();
    assert(hw.paused && hw.begins == 1 && hw.ends == 1 && hw.svc.blocked);
}
int main() {
    setup();
    for (unsigned n=1;n<=128;++n) {
        sleepScanoutPreSleep();
        sleepScanoutPreSleep();
        assert(hw.begins==n && hw.cold==n && hw.paused && y7Cycle.dualStop(gSleepState));
        sleepScanoutPostResume();
        sleepScanoutPostResume();
        assert(hw.ends==n && hw.wakes==n && hw.irqs==n && y7Cycle.rebuilds==n);
        assert(!hw.paused && !hw.svc.blocked && !gSleepScanoutStopped);
    }
    setup();
    hw.policy.externalActive = true;
    sleepScanoutPreSleep();
    assert(!hw.begins && y7Cycle.cancel(3,gSleepState,false,0,false));
    hw.policy.externalActive = false;
    hw.gcc.words[kGccDispAhbOff/4]=~0u;
    sleepScanoutPreSleep();
    assert(!hw.begins && !hw.cold);
    setup();
    hw.collapse = false; // cold entry cancelled after stop
    sleepScanoutPreSleep();
    assert(y7Cycle.cancel(3,gSleepState,false,0,false));
    sleepScanoutPostResume();
    assert(!hw.paused && !hw.irqs && !y7Cycle.rebuilds && hw.probes);
    setup();
    hw.stopStuck=true;
    sleepScanoutPreSleep();
    assert(!hw.paused && !hw.cold && !gSleepScanoutStopped && !gSleepState.stopped);
    assert(y7Cycle.cancel(3,gSleepState,false,0,false));
    for (int failure=0;failure<4;failure++) {
        setup();
        hw.stopStuck = failure==0;
        hw.freeze = failure==0 || failure==1;
        hw.lost = failure==2;
        hw.powerOK = failure!=3;
        sleepScanoutPreSleep();
        sleepScanoutPostResume();
        checkBlocked();
    }
#ifdef Y700_TM03
    for (unsigned link : {0u,1u}) {
        setup();
        sleepScanoutPreSleep();
        reg(link,kIntfFrames)=120;
        hw.resetLink=link;
        sleepScanoutPostResume();
        checkBlocked();
        assert(hw.wakes==1 && !y7Cycle.rebuilds && hw.restoreAttempts==1);
    }
    puts("PASS counter rollback on either link blocks IRQ restore, flips and duplicate wake");
    for (unsigned errors : {1u,2u}) {
        setup();
        hw.rejectWake = errors;
        sleepScanoutPreSleep();
        sleepScanoutPostResume();
        assert(hw.restoreAttempts==2);
        if (errors==1) {
            assert(hw.wakes==1 && hw.irqs==1 && !hw.paused && !hw.bandwidthStopped);
        } else {
            assert(!hw.wakes && !hw.irqs && hw.bandwidthStopped);
            checkBlocked();
            assert(hw.restoreAttempts==2);
        }
    }
    for (unsigned link : {0u,1u}) {
        for (bool lost : {false,true}) {
            setup();
            hw.collapse = false;
            for (unsigned i=0;i<2;++i) reg(i,kIntfTe)=reg(i,kIntfStatus)=0;
            sleepScanoutPreSleep();
            assert(gSleepState.stopped && !gSleepState.stoppedMask && !hw.cold);
            if (lost) reg(link,kIntfCountEn)=~0u;
            else reg(link,kIntfTe)=reg(link,kIntfStatus)=1;
            sleepScanoutPostResume();
            checkBlocked();
            assert(hw.wakes==1 && !hw.restoreAttempts && reg(link,kIntfTe)==unsigned(!lost));
        }
    }
    puts("PASS idle wake blocks inaccessible registers and unsolicited link activation");
    for (unsigned mask : {0u,1u,2u}) {
        setup();
        hw.collapse = false;
        hw.rejectWake = 2;
        for (unsigned link=0;link<2;++link)
            reg(link,kIntfTe)=reg(link,kIntfStatus)=(mask >> link) & 1u;
        sleepScanoutPreSleep();
        assert(gSleepState.stopped && !hw.bandwidthStopped && !hw.cold);
        sleepScanoutPostResume();
        assert(!hw.restoreAttempts && !hw.paused && !y7Cycle.unsafe && !gColdFailed);
        for (unsigned link=0;link<2;++link)
            assert(reg(link,kIntfTe)==((mask >> link) & 1u));
    }
    puts("PASS no bandwidth reacquisition after partial stop, two failed requests keep links paused");
#endif
    puts("PASS staged pre-sleep and wake: 128 duplicate pairs, cancellation, dock, clock, undo and wake faults");
}
