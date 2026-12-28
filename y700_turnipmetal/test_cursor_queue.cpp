// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026 chenyuhao0628 and contributors.
// The phased cursor workload follows patch 02 at 83aa233d. All admission,
// job ownership and completion decisions come from the staged internal GOP.
#include "GopCompose.h"
#include "GopPanelPower.h"
#include "SwapChainTimeline.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

using gopcompose::Job;
constexpr int kIOReturnSuccess=0, kIOReturnUnsupported=-1;
static thread_local bool locked;
using IOLock=std::mutex;
static std::function<void()> afterUnlock;
static void IOLockLock(IOLock *m) { assert(!locked); m->lock(); locked=true; }
static void IOLockUnlock(IOLock *m) {
    assert(locked);
    locked=false;
    m->unlock();
    if (afterUnlock) {
        auto action=std::move(afterUnlock);
        afterUnlock=nullptr;
        action();
    }
}
static void IOLockWakeup(IOLock *,void *,bool) { assert(locked); }
static uint64_t mach_absolute_time() { static uint64_t time; return ++time; }
static void absolutetime_to_nanoseconds(uint64_t t,uint64_t *out) { *out=t; }
#define erhaiTrace(...) ((void)0)

struct OSObject {
    mutable unsigned refs=0, retained=0, released=0;
    void retain() const { assert(!locked); ++retained; ++refs; }
    void release() const { assert(!locked && refs); ++released; --refs; }
    void balanced() const { assert(!refs && retained==released); }
};
struct IOSurface : OSObject {};
struct IOFence : OSObject { unsigned completed=0; };
struct IOMFBSwapIORequest {
    alignas(8) unsigned char bytes[4056]{};
    IOFence fences[4];
    bool hasFence[4]{};
    unsigned finishes=0, notifications=0, releases=0;
    bool dropped=false;
};
struct NativeGopDisplay;
using IOMobileFramebufferLegacy=NativeGopDisplay;
void y700CursorDropped(IOMobileFramebufferLegacy *,bool);
void y700CursorFence(IOFence *f,int result) {
    assert(!locked && result==kIOReturnSuccess && f && f->refs==1 && !f->completed);
    ++f->completed;
}
#include "Types.inc"
static_assert(kCurrentSwap==8192 && kSwapLayerCount==4 && kSwapMainSurface==3336);
static_assert(kSwapLayers==1144 && kSwapID==1140 && kSwapDropReasons==1164);

struct NativeGopDisplay {
    alignas(8) unsigned char instance[9120]{};
    std::array<IOSurface,8> surfaces{};
    IOSurface *shown[4]{};
    std::deque<IOMFBSwapIORequest> requests;
    gopswap::SwapChainTimeline timeline{};
    std::vector<unsigned> normal, discarded;
    gopcompose::Pipeline fPipe{};
    gopcompose::Slot fSlot{};
    gopcompose::Busy fBusy{};
    gopcompose::PanelPower fPanelPower{};
    IOLock mutex;
    IOLock *fCopyLock=&mutex;
    unsigned fDefer=gopcompose::kDeferAlways, fCursorMode=1;
    uint32_t fInFlightCount=0;
    uint64_t fDoneSerial=0, fWaitSerial=0, fAbortSerial=0, fDropped=0, fDeferred=0;
    uint64_t fCopyRequestTime=0, fCopiesSkipped=0, fDeferNs=0, fDeferMaxNs=0;
    uint64_t fPendingRelbufAbs=0, fLastLatchAbs=0;
    bool fBootPending=false, fCopyStop=false, fFlipMode=true, fLastFlipped=true;
    unsigned fPanelPolls=0;
    bool fPowerPublished=false, fPowerPublishedOn=false, fDpuPanel=false, fBacklightCallout=false;
    uint32_t fPanelSystem=0, fPanelAPI=0;
    static constexpr unsigned kIOMessageServicePropertyChange=1;
    void messageClients(unsigned, char *) {}
    void setProperty(const char *, bool) {}
    void backlightCallout(bool) { assert(false); }
    Job working{};
    unsigned unmaps=0;
#include "Methods.inc"
    using Entry=decltype(fInFlight)::Entry;
    static_assert(sizeof(Entry)==32 && offsetof(Entry,id)==8 && offsetof(Entry,serial)==16 && offsetof(Entry,start)==24);
    static_assert(sizeof(fInFlight)==520);

    IOMFBSwapIORequest *&current() { return at<IOMFBSwapIORequest *>(this,kCurrentSwap); }
    static IOSurface *&surface(IOMFBSwapIORequest *s,unsigned i) { return at<IOSurface *>(s,3336+8*i); }
    static IOFence *&fence(IOMFBSwapIORequest *s,unsigned i) { return at<IOFence *>(s,3304+8*i); }
    static void *&dma(IOMFBSwapIORequest *s,unsigned i) { return at<void *>(s,3192+8*i); }
    void finishSwap(uint32_t id) {
        assert(!locked && current() && timeline.isOutstanding(id));
        assert(!current()->finishes++ && !current()->releases);
        timeline.noteFinished(id);
    }
    int notify(uint32_t swapID) {
#include "Notify.inc"
        ++current()->notifications;
        return kIOReturnSuccess;
    }
    // The real ABI-2 false branch completes the request, but it would also
    // try to unmap any remaining surface. Only the family owns the request.
    void family(bool present) {
        auto *req=current();
        assert(!locked && req && !req->releases);
        const unsigned id=at<uint32_t>(req,kSwapID);
        assert((notify(id)==kIOReturnSuccess)==present);
        if (!present) {
            assert(at<uint32_t>(req,kSwapDropReasons)&1);
            assert(fInFlightCount==fInFlight.count && fPipe.pending);
            assert(fWaitSerial==fInFlight.front().serial);
            req->dropped=true;
            discarded.push_back(id);
        } else normal.push_back(id);
        for (unsigned i=0;i<4;++i) {
            auto *&s=surface(req,i);
            auto *&f=fence(req,i);
            if (!present) {
                if (s) ++unmaps;
                assert(!s && !f && !dma(req,i));
                continue;
            }
            if (f) { y700CursorFence(f,kIOReturnSuccess); f->release(); f=nullptr; }
            if ((at<uint32_t>(req,kSwapLayers)>>i)&1) {
                if (shown[i]) shown[i]->release();
                shown[i]=s;
                s=nullptr;
            }
            if (s) { s->release(); s=nullptr; }
        }
        ++req->releases;
        current()=nullptr;
    }
    void swap_complete_gated() { family(true); }
    void admit(IOMFBSwapIORequest *swap) {
        const uint32_t swapID=at<uint32_t>(swap,kSwapID);
#include "Admission.inc"
    }
    IOMFBSwapIORequest *submit(unsigned mask,IOSurface *cursor,IOSurface *base=nullptr,bool fences=true) {
        assert(!current() && !fInFlight.full());
        auto *s=&requests.emplace_back();
        const uint32_t id=uint32_t(requests.size());
        at<uint32_t>(s,kSwapID)=id;
        at<uint32_t>(s,kSwapLayers)=mask;
        for (unsigned i=0;i<4;++i) if ((mask>>i)&1) {
            IOSurface *img=i==0 ? base : i==1 ? cursor : &surfaces[i+4];
            surface(s,i)=img;
            if (img) img->retain();
            if (fences && img) {
                s->hasFence[i]=true;
                fence(s,i)=&s->fences[i];
                fence(s,i)->retain();
            }
        }
        current()=s;
        timeline.noteSubmit(id);
        admit(s);
        assert(!current() && fInFlightCount==fInFlight.count);
        assert(fWaitSerial==(fInFlight.empty()?0:fInFlight.front().serial));
        return s;
    }
    bool take() {
        IOLockLock(fCopyLock);
        const bool ok=!fCopyStop && !fBootPending && fPanelPower.canPresent() && !fBusy.serial &&
                      gopcompose::takeJob(fSlot,fBusy,&working);
        IOLockUnlock(fCopyLock);
        return ok;
    }
    void done(bool complete=true) {
        assert(fBusy.serial && !fBootPending);
        IOLockLock(fCopyLock);
        const bool signal=gopcompose::finishJob(fBusy,&fDoneSerial,fWaitSerial);
        IOLockUnlock(fCopyLock);
        releaseJob(working);
        working={};
        if (complete && signal) assert(completeInFlight());
    }
    void drain() {
        if (fBusy.serial) done();
        while (take()) done();
        completeInFlight();
        assert(!fBusy.serial && !fSlot.busy && !fInFlightCount && !fWaitSerial);
        assert(!timeline.outstandingCount && !timeline.reconciled && !timeline.evicted);
        assert(!fPipe.pending && !unmaps && fDropped==discarded.size());
        assert(normal.size()+discarded.size()==requests.size());
    }
    void finish() {
        drain();
        for (const auto &s : requests) {
            assert(s.finishes==1 && s.releases==1 && s.notifications==unsigned(!s.dropped));
            for (unsigned i=0;i<4;++i) {
                assert(s.fences[i].completed==unsigned(s.hasFence[i]));
                s.fences[i].balanced();
            }
        }
        for (unsigned i=0;i<4;++i) {
            if (shown[i]) shown[i]->release();
            if (auto *p=static_cast<const IOSurface *>(fPipe.layers.surface[i])) p->release();
        }
        for (const auto &s : surfaces) s.balanced();
    }
};

void y700CursorDropped(IOMobileFramebufferLegacy *display,bool present) {
    assert(!present);
    display->family(false);
}

static unsigned phased(unsigned hz,unsigned phase,bool control) {
    NativeGopDisplay d;
    auto &surface=d.surfaces;
    d.submit(3,&surface[0],&surface[5]);
    d.drain();
    unsigned activeSlot=0, pool[]={1,2,3};
    unsigned unavailable=0, peak=0;
    const unsigned period=165*20, offset=165*phase;
    unsigned nextLatch=0;
    for (unsigned step=0;step<198;++step) {
        const unsigned now=step*hz*20;
        if (d.fBusy.serial && now>=nextLatch) {
            d.done();
            if (d.take()) nextLatch+=period;
        }
        unsigned p=0;
        while (p<3 && surface[pool[p]].refs) ++p;
        if (p==3) { ++unavailable; continue; }
        const unsigned chosen=pool[p];
        for (;p<2;++p) pool[p]=pool[p+1];
        pool[2]=activeSlot;
        activeSlot=chosen;
        d.submit(2,&surface[chosen]);
        if (!d.fBusy.serial && d.take()) nextLatch=now+period-((now+period-offset)%period);
        unsigned used=0;
        for (unsigned i=0;i<4;++i) used+=surface[i].refs!=0;
        if (used>peak) peak=used;
    }
    d.finish();
    assert(d.requests.size()==1+198-unavailable);
    if (control) {
        assert(d.discarded.empty());
        if (hz==60 || hz==90) assert(unavailable>0 && peak==4);
    } else {
        assert(unavailable==0 && peak<=3);
        if (hz==60) assert(d.discarded.size()>50);
    }
    return unavailable;
}

static void orderAndRetention() {
    NativeGopDisplay d;
    auto &s=d.surfaces;
    auto *taken=d.submit(3,&s[0],&s[4]);
    assert(d.take());
    auto *cursor=d.submit(2,&s[1]);
    auto *base=d.submit(1,nullptr,&s[5]);
    assert(!cursor->finishes);
    auto *next=d.submit(2,&s[2]);
    assert(!taken->finishes && !base->finishes && !next->finishes && cursor->dropped);
    assert(!s[1].refs && d.fInFlightCount==3 && d.fWaitSerial==1);
    d.done();
    assert(taken->finishes && !base->finishes && d.take());
    d.done(false); // copy finished, but its work-loop event has not arrived
    auto *old=d.submit(2,&s[3]);
    d.submit(2,&s[3]);
    assert(!next->finishes && !base->finishes && old->dropped && s[3].refs);
    assert(d.completeInFlight());
    assert(next->finishes && base->finishes && !next->dropped && !base->dropped);
    d.finish();
    assert((d.normal==std::vector<unsigned>{1,3,4,6}));
    assert((d.discarded==std::vector<unsigned>{2,5}));
}

static void masksAndOwnership() {
    NativeGopDisplay d;
    auto &s=d.surfaces;
    d.submit(3,&s[0],&s[4]);
    d.drain();
    auto *mixed=d.submit(3,nullptr,&s[5]);
    auto *noop=d.submit(2,nullptr);
    auto *cursor=d.submit(2,&s[1]);
    assert(!mixed->finishes && !noop->finishes && d.fInFlightCount==3);
    auto *other=d.submit(6,&s[2]);
    assert(cursor->dropped && !other->finishes && !noop->finishes);
    d.submit(2,nullptr);
    assert(!other->finishes && d.fInFlightCount==4);
    d.drain();
    assert((d.normal==std::vector<unsigned>{1,2,3,5,6}));
    auto *first=d.submit(2,&s[1],nullptr,false);
    auto *hide=d.submit(2,nullptr);
    assert(first->dropped && !hide->finishes);
    d.submit(2,&s[2]);
    assert(hide->dropped);
    d.drain();
    auto *mapped=d.submit(2,&s[3]);
    d.dma(mapped,1)=mapped;
    d.submit(2,&s[1]);
    assert(!mapped->finishes && !mapped->fences[1].completed);
    d.dma(mapped,1)=nullptr;
    d.drain();
    // A request with any additional ownership stays on the family path.
    for (unsigned kind=0;kind<3;++kind) {
        auto *kept=d.submit(2,&s[2]);
        if (kind==0) {
            d.surface(kept,0)=&s[0];
            s[0].retain();
        } else if (kind==1) {
            d.fence(kept,3)=&kept->fences[3];
            kept->hasFence[3]=true;
            kept->fences[3].retain();
        } else d.dma(kept,0)=kept;
        d.submit(2,&s[1]);
        assert(!kept->finishes && !kept->fences[1].completed);
        d.dma(kept,0)=nullptr;
        d.drain();
        assert(kept->finishes==1 && !kept->dropped);
    }
    d.finish();
}

static void guardAndWrap() {
    for (unsigned guard=0;guard<4;++guard) {
        NativeGopDisplay d;
        auto &s=d.surfaces;
        for (unsigned i=0;i<13;++i) { d.submit(2,&s[i%3]); d.drain(); }
        assert(d.fInFlight.first==13);
        auto *held=d.submit(2,&s[1]);
        assert(d.take());
        if (guard==0) d.fBootPending=true;
        if (guard==1) d.fPanelPower.request(false);
        if (guard==2) d.fCopyStop=true;
        if (guard==3) d.fPanelPolls=1;
        std::vector<unsigned> expected;
        for (unsigned i=0;i<14;++i) {
            const bool mixed=i==2 || i==9;
            d.submit(mixed ? 3 : 2,&s[i%3],mixed ? &s[4] : nullptr);
            if (!mixed) expected.push_back(15+i);
        }
        assert(!d.fDropped && d.fInFlightCount==15 && !held->finishes);
        // Restore a valid admission context to drain the synthetic fixture.
        d.fBootPending=d.fCopyStop=false;
        d.fPanelPolls=0;
        if (guard==1) {
            d.fPanelPower.request(true);
            bool on=false;
            assert(d.fPanelPower.begin(on) && on);
            d.fPanelPower.finish(true);
        }
        d.submit(2,&s[3]);
        assert(!held->finishes && d.fInFlightCount==4 && d.discarded==expected);
        d.finish();
        assert(d.normal[13]==14 && d.normal[14]==17 && d.normal[15]==24 && d.normal[16]==29);
    }
    for (auto defer : {gopcompose::kDeferNever,gopcompose::kDeferWhenRead}) {
        NativeGopDisplay d;
        d.fFlipMode=false;
        d.fDefer=defer;
        d.submit(2,&d.surfaces[0]);
        d.submit(2,&d.surfaces[1]);
        d.submit(2,&d.surfaces[2]);
        d.finish();
        assert(!d.fDropped);
    }
    NativeGopDisplay disabled;
    disabled.fCursorMode=0;
    disabled.submit(1,nullptr,&disabled.surfaces[4]);
    disabled.submit(2,&disabled.surfaces[0]);
    disabled.submit(2,&disabled.surfaces[1]);
    disabled.finish();
    assert(!disabled.fDropped);
}

static void workerHandoff() {
    NativeGopDisplay d;
    d.submit(3,&d.surfaces[0],&d.surfaces[4]);
    d.drain();
    Job refresh{}, unused{};
    assert(d.fPipe.forcedRefreshJob(&refresh));
    d.retainJob(refresh);
    assert(gopcompose::offer(d.fSlot,refresh,&unused)==gopcompose::Offer::Taken);
    assert(d.take());
    auto *old=d.submit(2,&d.surfaces[1]);
    assert(d.fAbortSerial==refresh.serial);
    d.done();
    assert(!old->finishes);
    afterUnlock=[&] {
        std::thread worker([&]{ assert(d.take()); });
        worker.join();
    };
    auto *taken=d.submit(2,&d.surfaces[2]);
    assert(old->dropped && d.fBusy.overlay==&d.surfaces[2]);
    d.submit(2,&d.surfaces[3]);
    assert(!taken->finishes && d.timeline.isOutstanding(3));
    d.finish();
    assert((d.normal==std::vector<unsigned>{1,3,4}));
}

static void publishedPower() {
    for (bool api : {false,true}) {
        NativeGopDisplay d;
        auto &system=at<uint32_t>(&d,kSystemPowerState);
        auto &client=at<uint32_t>(&d,kAPIPowerState);
        system=client=1;
        d.powerChange();
        assert(d.fPowerPublishedOn && !d.fDpuPanel);
        d.submit(2,&d.surfaces[0]);
        assert(d.take());
        auto *old=d.submit(2,&d.surfaces[1]);
        d.done(false);
        (api ? client : system)=0;
        d.powerChange();
        assert(d.fPowerPublished && !d.fPowerPublishedOn && d.fPanelPower.canPresent());
        assert(d.completeInFlight()); // work-loop event before the next copy
        d.submit(2,&d.surfaces[2]);
        assert(!old->finishes && !d.fDropped && d.fInFlightCount==2);
        system=client=1;
        d.powerChange();
        d.drain();
        assert(old->finishes && !old->dropped);
        auto *active=d.submit(2,&d.surfaces[0]);
        d.submit(2,&d.surfaces[1]);
        assert(active->dropped && d.fDropped==1);
        d.finish();
    }
}

int main(int argc,char **argv) {
    assert(argc==2);
    const bool control=!std::strcmp(argv[1],"control");
    if (!control) {
        orderAndRetention();
        masksAndOwnership();
        guardAndWrap();
        workerHandoff();
        publishedPower();
        std::puts("PASS unstarted cursor admission, pending boot, mixed layers, FIFO, wake and exact fence retirement");
    }
    for (unsigned hz : {60u,90u,120u,144u,165u}) {
        unsigned lost=0;
        for (unsigned phase=0;phase<20;++phase) lost+=phased(hz,phase,control);
        assert(lost==(control && hz==60 ? 1768u : control && hz==90 ? 708u : 0u));
        std::printf("%s %u Hz, 20 phases, %u unavailable, all accepted swaps accounted\n",argv[1],hz,lost);
    }
}
