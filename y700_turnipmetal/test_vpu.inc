// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026 chenyuhao0628 and contributors.
// Derived from the pre-PAS failure cases in b1f341c6, patch 06.
#include <atomic>
#include <mutex>
#include <thread>
#include "VideoEncSession.h"
#include "vt/Sm8750VideoCodec.h"

static void checkIsolated(Run &x, int reason) {
    auto &b=*x.b;
    auto &m=*x.m;
    CHECK(b.quarantineReason==reason);
    const auto reads=b.ops.reads, writes=b.log.writes, frees=m.dmaFrees;
    const auto calls=m.calls;
    CHECK(b.teardown()==reason && b.teardown()==reason);
    CHECK(b.ops.reads==reads && b.log.writes==writes && m.dmaFrees==frees && m.calls==calls);
    quiet(m,"repeat teardown");
}

static void testPrePas() {
    static_assert(kStepFwFile==30 && kStepFwPin==31 && kStepFwParse==32 && kStepFwMeta==33 && kStepPasInit==34);
    for (int step=30;step<=35;++step) {
        Run x(6);
        auto &b=*x.b;
        auto &m=*x.m;
        const int errors[]={kErrFwFile,kErrFwPin,kErrFwImage,kErrNoMemory,kErrScm,kErrScm};
        if (step==30) m.f.noFile=true;
        if (step==31) m.image[0x1100]^=1;
        if (step==32) {
            ImageSpec spec;
            spec.notElf=true;
            m.image=makeImage(spec);
            x.pin=pinOf(m.image);
            b.firmware.pinBytes=x.pin.bytes;
            b.firmware.pinSha=x.pin.sha;
        }
        if (step==33) m.f.noMeta=true;
        if (step==34) m.f.scmFail="init";
        if (step==35) m.f.scmFail="memsetup";
        const int rc=x.go();
        std::printf("VPU stage %d rc %d powered %u held %u frees %u cleanup %d\n",
                    step,rc,unsigned(b.pst.on),unsigned(b.dmaHeld),m.dmaFrees,b.teardownRc);
        CHECK(rc==errors[step-30] && b.rep.failedStep==step && b.rep.error==rc);
        CHECK(!b.firstHfi && b.quarantineReason==rc && m.dmaAllocs==1);
        CHECK(m.releases==unsigned(step!=30) && m.metaFrees==unsigned(step!=30));
        if (step<34) {
            CHECK(m.calls.empty() && !b.fst.initDone && !b.fst.loaded);
            CHECK(!b.teardownRc && m.allOff() && !b.pst.on && !b.dmaHeld && m.dmaFrees==1);
            CHECK(!b.routed.bank && !b.routed.group[0] && !b.routed.group[1]);
            CHECK(!b.mem.uc && !b.dma.uc && !b.dma.tables && m.phys.empty());
            const int route=m.last("smmu route-off"), bank=m.last("smmu bank-sync");
            const int global=m.last("smmu global-sync"), off=m.last("mm1 off");
            CHECK(route>=0 && route<bank && bank<global && global<off && off<m.first("dma free"));
            released(m,b.plan);
        } else {
            CHECK(!m.calls.empty() && b.teardownRc==rc && b.pst.on && b.dmaHeld && !m.dmaFrees);
        }
        checkIsolated(x,rc);
    }
    for (unsigned fault=1;fault<=5;++fault) {
        Run x(6);
        x.m->f.noFile=true;
        x.m->f.atRead=fault;
        auto &b=*x.b;
        const int reason=fault<=2 ? kErrSmmu : fault==5 ? kErrOffCheck : kErrFwFile;
        CHECK(x.go()==kErrFwFile && b.rep.error==kErrFwFile && b.rep.failedStep==kStepFwFile);
        CHECK((b.watchdogSeen!=0)==(fault==3) && (b.rep.fsr!=0)==(fault==4));
        CHECK(x.m->calls.empty() && b.dmaHeld && !x.m->dmaFrees && b.teardownRc==reason);
        if (fault==5) {
            CHECK(b.pst.offWarnings && x.m->allOff());
            released(*x.m,b.plan);
        } else CHECK(b.pst.on);
        checkIsolated(x,reason);
    }
    for (unsigned held=0;held<2;++held) {
        Run x(6);
        x.m->f.noFile=true;
        x.b->fst.initDone=held==0;
        x.b->fst.loaded=held==1;
        CHECK(x.go()==kErrFwFile && x.b->teardownRc==kErrFwFile);
        CHECK(x.b->dmaHeld && x.b->pst.on && !x.m->dmaFrees && x.m->calls.empty());
        checkIsolated(x,kErrFwFile);
    }
    Run power(6);
    power.m->f.gdscStuck=true;
    CHECK(power.go()==kErrGdsc && power.b->rep.failedStep==kStepCtrlGdsc);
    CHECK(power.b->dmaHeld && power.b->teardownRc==kErrGdsc && !power.m->dmaFrees);
    checkIsolated(power,kErrGdsc);
    Run diagnostic(4);
    diagnostic.m->f.noFile=true;
    CHECK(diagnostic.go()==kErrFwFile && diagnostic.m->allOff() && !diagnostic.b->dmaHeld);
    CHECK(!diagnostic.b->quarantineReason && !diagnostic.b->teardownRc);
    quiet(*diagnostic.m,"level 4 retains diagnostic cleanup");
}

namespace nativeTest {
using KernelHw=Model;
struct IOMemoryDescriptor {};
static Run *machine;
#define gBringup (*machine->b)
#include "NativeTypes.inc"
static Options gArgs;
static vload::Sessions gSessions;
static NativeOwner *gDecoders[vload::kMaxSessions];
static NativeEncOwner *gEncoders[vload::kMaxSessions];
static session::Observation gPreviousNative;
static std::mutex gate;
static std::mutex *gCoreLock=&gate;
static bool gSystemSleeping;
static thread_local bool locked;
static std::atomic<bool> entering, reading, returned;
static void IOLockLock(std::mutex *lock) { entering=true; lock->lock(); locked=true; }
static void IOLockUnlock(std::mutex *lock) { locked=false; lock->unlock(); }
static uint64_t nowUs() { return machine->m->nowUs(); }
static void nativeTimeoutSnapshot(void *,const session::SelfTest<Bringup<KernelHw>> &) { CHECK(false); }
static void note(const char *,...) {}
static void nativeStartTrace(Bringup<Model> &,uint32_t,bool,int) {}
static void nativeSnapshot(NativeOwner &,bool mmio) { CHECK(!mmio); }
static void irisIrqEnable() { CHECK(false); }
static void irisIrqDisable(Bringup<Model> &) {}
static void freeZeroCopyPin(void *) { CHECK(false); }
static unsigned enabled, queries, attached;
static unsigned bootArg(const char *key,unsigned fallback) {
    CHECK(!std::strcmp(key,"yvv") && fallback==0);
    ++queries;
    return enabled;
}
static int sm8750_video_vt_attach() { ++attached; return 0; }
static struct {
    bool dmaAllocCore(Dma &d) { return machine->m->dmaAlloc(d); }
    void dmaOwners(const char *) {}
} gHw;
#include "NativeOps.inc"

static void waitForOpen() {
    // The real prepare owns CoreHold. Let open pass the ready query and
    // reach the lock before reporting the firmware failure.
    CHECK(locked);
    if (!locked) return;
    entering=false;
    reading=true;
    while (!entering && !returned) std::this_thread::yield();
    CHECK(entering && !returned);
}

static void run() {
    gArgs.level=6;
    // A clean layout refusal still returns both the budget and the slot.
    for (bool encode : {false,true}) {
        Run x(6);
        machine=&x;
        enabled=1;
        gSessions={};
        reserveBoot();
        uint32_t sid=0, next=0;
        CHECK(!sm8750_video_native_open(&sid) && gSessions.index(sid)==0);
        if (encode) {
            gEncoders[0]=new NativeEncOwner;
            gEncoders[0]->residentCleanReject=true;
            CHECK(!x.b->admit(gEncoders[0]->lease));
        } else {
            gDecoders[0]=new NativeOwner;
            gDecoders[0]->residentCleanReject=true;
            CHECK(!x.b->admit(gDecoders[0]->lease));
            gDecoders[0]->loanActive[0]=true;
            CHECK(sm8750_video_native_close(sid)==-16 && gSessions.index(sid)==0);
            gDecoders[0]->loanActive[0]=false;
        }
        const auto close=encode ? sm8750_video_native_enc_close : sm8750_video_native_close;
        CHECK(!close(sid) && !x.b->leaseCount() && !gEncoders[0] && !gDecoders[0]);
        CHECK(gSessions.entries[0].phase==vload::Sessions::Idle && !x.b->quarantineReason);
        CHECK(!sm8750_video_native_open(&next) && sid!=next && gSessions.index(next)==0);
        CHECK(!close(next) && sm8750_video_native_ready() && x.m->dmaFrees==0);
        quiet(*x.m,"clean unstarted session");
    }
    for (bool encode : {false,true}) for (bool blocked : {false,true}) {
        Run x(6);
        machine=&x;
        gSessions={};
        CHECK(!sm8750_video_native_ready());
        enabled=queries=attached=0;
        reserveBoot();
        CHECK(queries==2 && !attached && !sm8750_video_native_ready() && !x.m->dmaAllocs);
        enabled=1;
        reserveBoot();
        CHECK(queries==4 && attached==1 && sm8750_video_native_ready() && x.m->dmaAllocs==1);
        uint32_t sid=0;
        CHECK(!sm8750_video_native_open(&sid) && gSessions.index(sid)==0);
        const auto close=encode ? sm8750_video_native_enc_close : sm8750_video_native_close;
        x.m->f.noFile=true;
        x.m->f.atRead=blocked ? 1u : 0u;
        x.m->f.duringRead=waitForOpen;
        reading=returned=false;
        int result=0;
        session::EncParams params;
        params.width=320; params.height=240;
        const uint8_t vpcc[]={1,0,0,0,0,51,0x82,1,1,1,0,0};
        codec::Config format;
        CHECK(codec::parseVp9(vpcc,sizeof vpcc,320,240,format) && codec::nativeAdmitted(format));
        std::atomic<bool> finished=false, observe=true, started=false;
        std::thread waiter([&] {
            while (!reading && !finished) std::this_thread::yield();
            if (!reading) return;
            uint32_t other=0;
            result=sm8750_video_native_open(&other);
            returned=true;
        });
        uint64_t readySamples=0;
        std::thread observer([&] {
            while (observe.load(std::memory_order_relaxed)) {
                if (sm8750_video_native_ready()) ++readySamples;
                started.store(true,std::memory_order_relaxed);
            }
        });
        while (!started) std::this_thread::yield();
        const int rc=encode ? sm8750_video_native_enc_prepare(sid,&params) :
                              sm8750_video_native_prepare(sid,&format);
        finished=true;
        const int reason=blocked ? kErrSmmu : kErrFwFile;
        CHECK(rc==kErrFwFile && x.b->quarantineReason==reason && x.b->teardownRc==(blocked ? reason : kOk));
        observe=false;
        observer.join();
        waiter.join();
        auto failed=[](auto *owner) {
            return owner && owner->error==kErrFwFile && !owner->prepared && !owner->attempted &&
                   !owner->residentCleanReject && owner->lease.admitted && !owner->lease.arena.cpu;
        };
        CHECK(!locked && reading && returned && x.b->leaseCount()==1);
        CHECK(encode ? failed(gEncoders[0]) : failed(gDecoders[0]));
        CHECK(readySamples>0);
        CHECK(result==-45 && gSessions.serial==1 && sm8750_video_native_ready()==blocked);
        uint32_t other=0;
        CHECK(sm8750_video_native_open(&other)==-45 && !other);
        const auto reads=x.b->ops.reads, writes=x.b->log.writes;
        CHECK(close(sid)==kErrFwFile && close(sid)==-22);
        CHECK(gSessions.entries[0].phase==vload::Sessions::Poisoned && gSessions.index(sid)==-1);
        CHECK(x.b->teardownRc==reason && x.b->quarantineReason==reason && x.b->leaseCount()==1);
        CHECK(x.b->ops.reads==reads && x.b->log.writes==writes && x.m->calls.empty());
        CHECK(x.m->dmaAllocs==1 && x.m->dmaFrees==unsigned(!blocked));
        CHECK(encode ? gEncoders[0]!=nullptr : gDecoders[0]!=nullptr);
        quiet(*x.m,"native early close");
        // End of the model's lifetime. The service keeps quarantined owners.
        delete gEncoders[0]; gEncoders[0]=nullptr;
        delete gDecoders[0]; gDecoders[0]=nullptr;
    }
    machine=nullptr;
}
#undef gBringup
} // namespace nativeTest
