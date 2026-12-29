// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// A deterministic work-loop peer. Each sleep on the real slot runs one
// step on the other side with the lock dropped. Worker joins use real locks.
using OSObject = NativeGopDisplay;
using IOInterruptEventSource = int;
struct Events {
    unsigned count = 0;
    void interruptOccurred(void *, void *, int) { ++count; }
} events, *fJobDone = &events;
PanelPower fPanelPower;
Pipeline fPipe;
Busy fBusy{};
InFlight<int, 4> flights;
int fPanelSystem = 0, fPanelAPI = 0;
bool fCopyAB = false, fPanelNeedsWake = false, fPanelTouch = false;
bool fShotEnabled = true, fLastFlipped = false, fUnfinished = false;
unsigned fCopyModeWanted = 0, fCopyMode = 0, fAbSwitches = 0;
uint64_t fWakeLate = 0, fWakeMaxNs = 0, fCopyRequestTime = 0, fShotEpoch = 0;
uint64_t fWaitSerial = 0, fDoneSerial = 0, fPresentedContent = 0;
bool fDpu = true, fFlipMode = true, fHwCursor = false, fDamageMode = true;
bool fFrameCovered = true, fDamageAuditOff = false, fBacklightCallout = false;
bool fAuditFailedNow = false;
unsigned fHardwareScaledFrames = 0, fHardwareScaleRefusals = 0, fLastFullCompose = 0;
unsigned fFlips = 0, fCursorJobs = 0, fRefreshAborts = 0, fFlipCopies = 0, fCursorForced = 0;
unsigned fRefreshPolicy = kRefreshUncovered;
int fCursorX = 0, fCursorY = 0;
const RowSource *shown = nullptr;
const RowSource *&fFlippedSurface = shown;
BaseGeometry fFlippedGeometry{};
unsigned mode = 0, boots = 0, released = 0, reads = 0, complete = 0;
unsigned sleeps = 0, wakes = 0;
bool allowBoot = false, softwareTick = false;
#ifdef Y700_TM03
enum { kBusyTile=24, kBusyExpiry, kBusyStop, kNewerSwap, kPauseWake, kWakeReplay, kWakeBusy, kLateRefresh, kNoBaseCursor };
#endif

#ifdef Y700_BLANK_WAKE
bool sleepAtFence=false, wakeWhileParking=false;
#endif
void releaseSurfaceMaps() { assert(false); }
void releaseJob(const Job &) { ++released; }
void setFlippedSurface(const RowSource *s, BaseGeometry) {
    if (!s && shown) assert(allowBoot || fCopyStop);
    shown = s;
}
bool waitFrame(const Job &job, uint32_t &) {
    if (!job.serial) return true; // preservation rechecks the previous surface
    ++reads;
#ifdef Y700_BLANK_WAKE
    if (sleepAtFence) { sleepAtFence=false; blankTransition(false); }
#endif
#ifdef Y700_TM03
    if (mode >= kBusyTile && mode <= kNewerSwap && job.serial==2) {
        assert(job.refresh == (reads>2));
        return mode==kBusyTile && reads==4;
    }
    if (mode==kNewerSwap && job.serial==3) {
        assert(job.refresh && fPanelPolls==1 && fBusy.serial==3 && !fSlot.busy);
    }
    if (mode==kPauseWake) assert(job.refresh == (reads>1));
    if (mode==kWakeBusy && reads==2) return false;
    if (mode==kNoBaseCursor) return false;
#endif
    if ((mode == 20 || mode == 23) && job.serial == 1) return false;
    if (mode >= 16 && mode <= 19 && job.serial == 2) {
        assert(!job.base && job.overlay);
        return false;
    }
    return (mode != 7 && mode != 21 && mode != 22) || job.serial != 2;
}
void setPanelPower(bool on, int, int) { ++(on ? wakes : sleeps); }
void publishDisplayPower(bool on) { assert(on); }
void backlightCallout(bool) { assert(false); }
void setProperty(const char *, uint64_t, int) {}
struct Image {
    y700frame::Layout layout{};
    bool compressed = false;
    bool tiled() const { return compressed; }
};
Image y700Image(const RowSource *s) {
    const bool tiled = s && s->format == kFormatBGRALossless;
    // The bands harness only names Layout::linear. A tiled source is never a row source.
    return {static_cast<y700frame::Layout>(tiled), tiled};
}
bool dpuFlip(const RowSource *s, Sm8750DpuFlipRequest *r) {
    assert(fShotEpoch & 1);
    if (s) {
#ifdef Y700_TM03
        if (mode>=kBusyTile && mode<=kNewerSwap && reads==1) return true;
        if (mode==kPauseWake && !wakes) {
            assert(fPanelPower.request(false));
            r->result=kSm8750DpuFlipPaused;
            return false;
        }
        if (mode==kLateRefresh && reads==1) {
            assert(fBusy.refresh);
            fAbortSerial=fBusy.serial;
            r->result=kSm8750DpuFlipLatch;
            return false;
        }
#endif
        if (mode == 18) { r->result = kSm8750DpuFlipFormat; return false; }
        if (mode >= 9 && mode < 16) {
            r->result = (mode & 1) ? kSm8750DpuFlipLatch : kSm8750DpuFlipFault;
            return false;
        }
        if (s->format == kFormatBGRA) return true;
        r->result = s->format == kFormatBGRALossless ? kSm8750DpuFlipLatch : kSm8750DpuFlipFormat;
        return false;
    }
    r->result = allowBoot ? kSm8750DpuFlipShown : kSm8750DpuFlipPaused;
    if (mode == 2 || (mode >= 16 && mode <= 19 && reads == 2)) {
        for (unsigned y=0; y<4; ++y) {
            const auto *row = reinterpret_cast<const uint32_t *>(fScanout+y*fVideo.v_rowBytes);
            for (unsigned x=0; x<4; ++x) assert(row[x] == kBlack);
            assert(row[4] == 0xffedab34);
        }
    }
    ++boots;
#ifdef Y700_BLANK_WAKE
    if (wakeWhileParking) { wakeWhileParking=false; blankTransition(true); }
#endif
    if (boots == 1 && (mode == 3 || mode == 4)) {
        IOLockLock(fCopyLock);
        if (mode == 3) fCopyStop = true;
        else assert(fPanelPower.request(false));
        IOLockWakeup(fCopyLock, &fSlot, true);
        IOLockUnlock(fCopyLock);
    }
    return allowBoot;
}
bool y700_cursor_flip(void *, const RowSource *s, Sm8750DpuFlipRequest *r, bool, const BaseGeometry *,
                      bool, const RowSource *, const Overlay *, const Rect *) { return dpuFlip(s,r); }
bool compose(const Plan &p, const Job &j, const RowSource *b, const RowSource *, const Overlay &, Rect, bool *copied) {
    assert(!y700Image(b).tiled());
    const bool aborted = draw(p,j,b ? *b : RowSource{},copied);
    if (mode == 15 && p.damage) {
        assert(!aborted && *copied);
        fAuditFailedNow = refuseMemory = true;
    }
    return aborted;
}
#define GOPLOG(...) ((void)0)
#define erhaiTrace(...) ((void)0)
#define OSSafeReleaseNULL(p) ((p) = false)
void runJob(const Job &job, bool retired, bool covered, bool *flipped) {
    const auto *base = static_cast<const RowSource *>(job.base);
    const RowSource *cursor = nullptr;
    const Rect whole = panelRect(uint32_t(fVideo.v_width),uint32_t(fVideo.v_height)), onPanel{};
    const BaseGeometry geometry{whole,whole};
    const Overlay o{};
    const bool scaled = job.geometry.source.w != 0, fullDue = false;
    const unsigned jobStart = 1;
    if (!retired) {
        const auto fallback = unfinishedBootBack(fPanel,job.refresh,shown,geometry,whole);
        bool preserved = false, bootBack = false;
        fPanel.current = false;
#include "Preserve.inc"
        assert(bootBack == fallback.bootBack);
        return;
    }
#ifdef Y700_TM03
    const bool retry=fUnfinished;
#endif
#include "RunJob.inc"
    (void)latched;
}
bool completeInFlight() {
    decltype(flights)::Entry e;
    bool any = false;
    while (flights.popDone(fDoneSerial,&e)) {
        assert(e.serial == ++complete);
        any = true;
    }
    if (any && flights.empty()) fPipe.swapDone(fLastFlipped);
    return any;
}
void reconcileIdle_gated() {}
void swap_begin_gated() {
    auto *fVsyncEvent = this;
    const bool fHwVsyncLive = mode != 2, fPowerPublished = true, fPowerPublishedOn = true;
    const bool fVblIdleStop = true, fVblDarkStop = true, vsyncClients = false, timedHeld = false, hasActivity = true;
    const auto &fInFlight = flights;
    struct IOMFBSwapIORequest {};
    constexpr int kSwapQueueFirst = 0;
#include "Wake.inc"
    softwareTick = vbl.armSoftTimer;
}
template<class T> T at(NativeGopDisplay *,int) { return nullptr; }
#include "CopyLoop.inc"
#undef OSSafeReleaseNULL
#undef erhaiTrace
#undef GOPLOG

#ifdef Y700_TM03
void testPanelHold(unsigned scenario) {
    mode=scenario;
    gCopyThreads=1;
    fTables->init();
    uint32_t front[16]{}, producer[16]{};
    const RowSource a{reinterpret_cast<uint8_t *>(producer),16,4,4,kFormatBGRA};
    RowSource tile=a, later=a;
    tile.format=kFormatBGRALossless;
    fVideo={4,4,16};
    fScanout=reinterpret_cast<uint8_t *>(front);
    slotEvent=&fSlot;
    allowBoot=mode!=kLateRefresh;
    if (mode==kWakeBusy) {
        fRefreshPolicy=kRefreshOff;
        fPipe.refreshLeft=kRefreshTicks;
        swap_begin_gated();
        assert(!fPipe.refreshLeft);
    }
    auto submit=[&](const RowSource *s) {
        SwapLayers layers{};
        layers.mask=1;
        layers.surface[0]=s;
        LayerChange change{};
        Job job=fPipe.swapJob(layers,false,0,true,&change);
        const auto admitted=admitSwap(fSlot,fBusy,job,change,kDeferAlways);
        assert(admitted.waitSerial==job.serial && admitted.offer==Offer::Taken);
        if (flights.empty()) fWaitSerial=job.serial;
        flights.push({nullptr,0,job.serial,0});
        fPipe.pending=true;
    };
    auto retry=[&] {
        Job j{},displaced{};
        assert(fPipe.retryJob(fUnfinished,&j));
        assert(offer(fSlot,j,&displaced)==Offer::Taken);
    };
    if (mode==kNoBaseCursor) {
        fPanel.cursor={2,2,1,1};
        front[10]=0xff123456u;
        Job j{},displaced{};
        j.kind=Job::kCursor;
        j.overlay=&a;
        j.serial=1;
        assert(offer(fSlot,j,&displaced)==Offer::Taken);
    } else if (mode==kLateRefresh) {
        fPipe.layers.surface[0]=&a;
        fPipe.layers.geometry.source={0,0,2,2};
        fUnfinished=true;
        retry();
    } else submit(mode<=kNewerSwap ? &tile : &a);
    unsigned step=0;
    idle=[&] {
        assert(++step<=kRefreshTicks+4 && !(fShotEpoch&1));
        if (mode==kNoBaseCursor) {
            assert(!fUnfinished && !boots && released==1 && fPanel.cursor.empty());
            for (auto pixel : front) assert(pixel==kBlack);
            fCopyStop=true;
        } else if (mode==kLateRefresh) {
            if (step==1) {
                assert(fBusy.refresh && fBootPending && !released && !fDoneSerial && boots==1);
                const auto before=slotWakeups;
                jobDoneAction(this,nullptr,0);
                assert(softwareTick && slotWakeups>before);
                allowBoot=true;
            } else {
                assert(boots==2 && !panelHeld() && released==1 && fDoneSerial==1 && fUnfinished);
                fCopyStop=true;
            }
        } else if (mode==kPauseWake) {
            if (step==1) {
                assert(sleeps==1 && fBusy.serial==1 && !released && !fDoneSerial && !boots);
                assert(fPanelPower.request(true));
            } else {
                jobDoneAction(this,nullptr,0);
                assert(wakes==1 && !panelHeld() && complete==1 && reads==2 && released==1);
                assert(shown==&a && !boots && !fUnfinished);
                fCopyStop=true;
            }
        } else if (step==1) {
            jobDoneAction(this,nullptr,0);
            assert(complete==1 && !fPipe.pending && !fPipe.refreshLeft);
            if (mode==kWakeReplay || mode==kWakeBusy) {
                assert(shown==&a && fPanelPower.request(false));
            } else {
                assert(shown==&tile);
                submit(&a);
            }
        } else if (mode==kWakeReplay || mode==kWakeBusy) {
            if (step==2) {
                assert(sleeps==1 && fPanelPower.request(true));
            } else if (step==3 || (mode==kWakeBusy && step==4)) {
                jobDoneAction(this,nullptr,0);
                assert(wakes==1 && fUnfinished && !fPipe.refreshLeft);
                retry();
            } else {
                assert(shown==&a && reads==(mode==kWakeBusy ? 3u : 2u) && released==reads && !boots && !fUnfinished);
                fCopyStop=true;
            }
        } else if (panelHeld()) {
            assert(fBusy.serial==2 && fDoneSerial==1 && released==1 && !boots && shown==&tile);
            jobDoneAction(this,nullptr,0);
            assert(complete==1 && softwareTick && fPipe.pending);
            if (mode==kBusyStop) fCopyStop=true;
            if (mode==kNewerSwap) submit(&later);
        } else {
            jobDoneAction(this,nullptr,0);
            assert(!fBusy.serial && !fPipe.pending && complete==released);
            if (mode==kBusyExpiry) {
                assert(reads==kRefreshTicks+2 && !shown && boots==1 && fUnfinished);
            } else if (mode==kNewerSwap) {
                assert(shown==&later && complete==3 && reads==3 && !boots && !fUnfinished);
            } else {
                assert(mode==kBusyTile && shown==&a && complete==2 && reads==4 && !boots && !fUnfinished);
            }
            fCopyStop=true;
        }
    };
    copyLoop();
    if (mode==kBusyStop) assert(complete==1 && released==2 && !fBusy.serial && !boots);
    stopCopies();
    assert(live.empty());
    idle={};
    slotEvent=nullptr;
    gCopyThreads=6;
}
#endif

void testRetirement(unsigned scenario) {
#ifdef Y700_TM03
    if (!scenario) {
        for (unsigned test=kBusyTile; test<=kNoBaseCursor; ++test) {
            NativeGopDisplay d;
            d.testPanelHold(test);
        }
        puts("PASS TM03 busy tile: bounded poll, newer swap, stop, pause/wake, static replay and late refresh abort");
    }
#endif
    mode = scenario;
    const bool noRetirement = mode == 20 || mode == 23;
    const bool policyOff = mode == 21 || mode == 22;
    if (policyOff) fRefreshPolicy = kRefreshOff;
    if (mode == 20) fDpu = false;
    allowBoot = mode == 0 || mode == 18 || mode == 19 || mode == 21 || noRetirement;
    gCopyThreads = 1;
    fTables->init();
    uint32_t front[16]{}, producer[16]{}, padded[20]{};
    std::fill_n(producer,16,0xff223344u);
    uint64_t wide[16]{};
    std::fill_n(wide,16,0x3c00);
    const RowSource a{reinterpret_cast<uint8_t *>(producer),16,4,4,kFormatBGRA};
    const RowSource b{reinterpret_cast<uint8_t *>(wide),32,4,4,kFormatRGhA};
    fScanout = reinterpret_cast<uint8_t *>(front);
    fVideo = {4,4,16};
    const bool blank = mode == 2 || (mode >= 16 && !policyOff);
    if (blank) {
        std::fill_n(padded,20,0xffedab34);
        fScanout = reinterpret_cast<uint8_t *>(padded);
        fVideo.v_rowBytes = 20;
    }
    auto submit = [&](const RowSource *s) {
        Job job;
        job.kind = Job::kFull;
        job.base = s;
        fPipe.layers.surface[0] = s;
        job.flip = mode != 23;
        job.serial = ++fPipe.serial;
        const auto admission = admitSwap(fSlot,fBusy,job,{},kDeferAlways);
        assert(admission.waitSerial == job.serial);
        if (flights.empty()) fWaitSerial = job.serial;
        flights.push({nullptr,0,job.serial,0});
        fPipe.pending = true;
    };
    auto tiled = a;
    tiled.format = kFormatBGRALossless;
    submit(mode == 8 ? &tiled : &a);
    if (mode >= 9 && mode < 16) {
        fPanel.current = true;
        fSlot.job.frameAll = false;
        if (mode >= 11) fSlot.job.frameDamage = {1,1,2,2};
        refuseMemory = mode == 13 || mode == 14;
        if (mode == 15) {
            gCopyThreads = 4;
            fSlot.job.frameDamage.h = 1;
        }
    }
    slotEvent = &fSlot;
    unsigned step = 0;
    idle = [&] {
        assert(++step <= 4 && !(fShotEpoch & 1));
        if (mode >= 8 && mode < 16) {
            // The first attempted surface may still latch even without a shown predecessor.
            assert(!shown && !fPanel.flipped && !fPanel.current);
            if (step == 1) {
                if (mode == 15) assert(fDamageAuditOff && front[5] == producer[5] && !front[0]);
                else if (mode == 11 || mode == 12) assert(front[5] == producer[5] && !front[0]);
                else assert(!front[5]);
                assert(boots == 1 && !fDoneSerial && !released && events.count == 1);
                jobDoneAction(this,nullptr,0);
                assert(softwareTick && !complete);
                allowBoot = true;
            } else {
                assert(boots == 2 && released == 1 && fDoneSerial == 1 && fUnfinished);
                jobDoneAction(this,nullptr,0);
                fCopyStop = true;
            }
        } else if (step == 1) {
            if (noRetirement) assert(!shown && !fPanel.flipped && fUnfinished && !boots);
            else if (mode == 18) assert(!shown && fPanel.current && !fPanel.flipped && padded[0] == producer[0]);
            else assert(shown == &a && fPanel.flipped && events.count == 1);
            jobDoneAction(this,nullptr,0);
            assert(complete == 1 && !fPipe.pending);
            refuseMemory = mode != 6 && mode != 17;
            submit(blank ? nullptr : &b);
            if (mode >= 16 && mode <= 19) fSlot.job.overlay = &b;
        } else if (step == 2 && !allowBoot) {
            fprintf(stderr,"scenario %u, boot attempts %u, completed serial %llu\n",
                    mode,boots,static_cast<unsigned long long>(fDoneSerial));
            assert(mode != 3 && boots == 1 && shown == &a && fPanel.flipped);
            assert(released == 1 && fDoneSerial == 1 && fBusy.serial == 2 && events.count == 2);
            const auto before = slotWakeups;
            jobDoneAction(this,nullptr,0);
            assert(complete == 1 && fPipe.pending && softwareTick && slotWakeups > before);
            if (mode == 4) {
                assert(sleeps == 1 && fPanelPower.request(true));
                IOLockWakeup(fCopyLock,&fSlot,true);
            }
            if (mode == 5) submit(&b);
            allowBoot = true;
            refuseMemory = false;
        } else if (fPipe.pending) {
            assert((noRetirement ? !boots : boots != 0) && !shown && !fPanel.flipped && fBusy.serial == 0);
            assert(reads == (mode == 5 ? 3u : 2u));
            jobDoneAction(this,nullptr,0);
            assert(complete == reads && !fPipe.pending);
            refuseMemory = false;
            if (blank || mode == 5 || policyOff) {
                assert(!fUnfinished);
                fCopyStop = true;
                return;
            }
            assert(fUnfinished && !fPanel.current);
            Job retry, displaced;
            assert(fPipe.retryJob(true,&retry));
            assert(offer(fSlot,retry,&displaced) == Offer::Taken);
        } else {
            assert(!fUnfinished && fPanel.current && !shown);
            for (uint32_t p : front) assert(p == 0xffff0000);
            fCopyStop = true;
        }
    };
    copyLoop();
    if (blank)
        for (unsigned i=0; i<20; ++i) assert(padded[i] == (i%5 == 4 ? 0xffedab34 : kBlack));
    for (auto p : producer) assert(p == 0xff223344u);
    if (mode == 3) assert(boots == 1 && complete == 1 && step == 1 && fDoneSerial == 1);
    else if (mode >= 8 && mode < 16) assert(complete == 1 && reads == 1);
    else assert(complete >= 2 && reads == (blank || policyOff ? 2u : 3u));
    if (mode == 4) assert(sleeps == 1 && wakes == 1);
    assert(released == reads && !fBusy.serial);
    stopCopies();
    assert(live.empty());
    slotEvent = nullptr;
    idle = {};
    gCopyThreads = 6;
    refuseMemory = false;
}
