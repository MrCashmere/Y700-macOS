// SPDX-License-Identifier: BSD-2-Clause-Patent
// Origin: https://github.com/lenzhang/UniXNU-xiaomipad8pro commit 3365412ecd7bfe63fd7a7c83e309a25c8bec6119
// Copyright (c) 2026 Leo Zhang.
// VP9 sample adapted from tests/vt_contract_host.cpp. IRQ and wait services below use only host state.
using event_t = uintptr_t;
using wait_result_t = int;
constexpr int THREAD_UNINT=0, THREAD_AWAKENED=1, THREAD_CONTINUE_NULL=0, kMillisecondScale=1000000;
constexpr bool FALSE=false;
constexpr unsigned kIODirectionInOut=3;
struct IOSubMemoryDescriptor {
    static IOMemoryDescriptor *withSubRange(IOMemoryDescriptor *, uint32_t, uint32_t, unsigned) {
        CHECK(false);
        return nullptr;
    }
};
static uint32_t rd32(uintptr_t addr) { return machine->m->R(addr); }
static void wr32(uintptr_t addr, uint32_t value) { machine->m->R(addr)=value; }
static void dsb() {}
static void armcpu_spi_set_enabled(unsigned id, bool enable) { CHECK(id==kIrisIntid && !enable); }
static uint64_t mach_absolute_time() { return nowUs()*1000; }
static void absolutetime_to_nanoseconds(uint64_t n, uint64_t *p) { *p=n; }
static void nanoseconds_to_absolutetime(uint64_t n, uint64_t *p) { *p=n; }

static event_t eventKey;
static unsigned clears;
static std::atomic<unsigned> wakes;
static thread_local bool armed, timed, irqWaiter;
static std::latch blocked(2);
static void thread_wakeup_prim(event_t key, bool one, int reason) {
    CHECK(key==eventKey && !one && reason==THREAD_AWAKENED);
    ++wakes;
    wakes.notify_all();
}
static void assert_wait_timeout(event_t key, int mode, unsigned ms, unsigned scale) {
    CHECK(key==eventKey && mode==THREAD_UNINT && ms && scale==kMillisecondScale && !armed);
    armed=true;
}
static void assert_wait_deadline(event_t key, int mode, uint64_t deadline) {
    CHECK(key==eventKey && mode==THREAD_UNINT && deadline>mach_absolute_time() && !armed);
    armed=true;
    if (!timed) sm8750_video_native_wake(); // between registration and the generation recheck
}
static int current_thread() { return 0; }
static void clear_wait(int, int reason) {
    CHECK(armed && reason==THREAD_AWAKENED);
    armed=false;
    ++clears;
}
static int thread_block(int) {
    CHECK(armed);
    if (timed) { armed=false; return 0; }
    if (!irqWaiter) { CHECK(false); return 0; }
    blocked.count_down();
    wakes.wait(0);
    armed=false;
    return wakes==1 ? THREAD_AWAKENED : 0;
}
#include "NativeEvents.inc"

static void watchdogWake() {
    auto &q=gIrisIrq;
    q.statusVa=kIris+kWrapperIntrStatus;
    q.maskVa=kIris+kWrapperIntrMask;
    q.clearVa=kIris+kCpuCsA2hSoftIntClr;
    q.active=1;
    eventKey=uintptr_t(&q.eventGen);
    const auto seq=sm8750_video_native_event_seq();
    int results[2]={};
    auto wait=[&](unsigned i){
        irqWaiter=true;
        results[i]=sm8750_video_native_wait(seq,UINT64_MAX);
    };
    std::thread first(wait,0), second(wait,1);
    blocked.wait();
    machine->m->R(q.statusVa)=kWrapperIntrA2hWd;
    irisPrimaryIrq(nullptr);
    if (!wakes) {
        CHECK(false);
        wakes=~0u; // end the host wait with an error if the handler did not wake the workers
        wakes.notify_all();
    }
    first.join();
    second.join();
    CHECK(results[0]==1 && results[1]==1 && wakes==1 && !q.inFlight && !q.active);
    CHECK(q.watchdog==kWrapperIntrA2hWd && sm8750_video_native_event_seq()==seq+1);
    CHECK((rd32(q.maskVa)&kWrapperIntrA2hWd) && rd32(q.clearVa)==kClearXtensa2HostIntr);
    CHECK(sm8750_video_native_wait(seq,UINT64_MAX)==0);
    CHECK(sm8750_video_native_wait(seq+1,nowUs())==3);
    CHECK(sm8750_video_native_wait(seq+1,nowUs()+1)==0 && clears==1 && wakes==2 && !armed);
    timed=true;
    CHECK(sm8750_video_native_wait(seq+2,nowUs()+1)==2 && !armed);
    timed=false;
    machine->m->R(q.statusVa)=0; // the interrupt latch alone must reach native_poll
}

// Use the model's SMMU-backed command and message queues, including the real session id and ports.
enum class Fault { none, sessionError, dropRaw, dropInput, dropClose, badStop, badClose, tlb, system, smmu, timeout, watchdog,
                   failRaw, failInput, mixedRaw, mixedInput };

// The failed port terminates shutdown, including after an earlier session fault.
static unsigned rejectedPort(Fault f) {
    if (f==Fault::badStop || f==Fault::failRaw || f==Fault::mixedRaw) return 2;
    if (f==Fault::failInput || f==Fault::mixedInput) return 1;
    return 0;
}

struct Peer {
    Model &m;
    Fault fault;
    uint32_t encoderId=0;
    hfi::Ids ids{};
    std::vector<unsigned> closePorts{};
    std::vector<uint32_t> raw{};
    IOMemoryDescriptor md{};

    void reply(uint32_t type, uint32_t port, uint32_t flags, const uint32_t *buffer=nullptr, uint32_t target=0) {
        uint32_t msg[hfi::kBufferWords];
        hfi::begin(msg,target ? target : m.fw.session,ids);
        hfi::add(msg,type,flags,buffer ? session::enc_hfi::kPayloadBuffer : kHfiPayloadNone,buffer,buffer ? 16 : 0,ids,port);
        if (type==session::Settings) {
            const session::Psc psc;
            for (unsigned i : {1u,3u,5u}) {
                const uint32_t value=psc.value(i);
                hfi::add(msg,session::kPscIds[i],0,kHfiPayloadU32,&value,1,ids,port);
            }
        }
        m.qWrite(hfi::kMsgq,{msg,msg+msg[0]/4});
    }
    void startEncoder(uint32_t sid) {
        encoderId=sid;
        session::EncParams params;
        params.width=320;
        params.height=240;
        CHECK(sm8750_video_native_enc_prepare(sid,&params)==kOk);
        uint32_t input=0, capacity=0;
        uint8_t *cpu=nullptr;
        CHECK(!sm8750_video_native_enc_acquire_input(sid,&input,&cpu,&capacity) && cpu && capacity);
        CHECK(!sm8750_video_native_enc_submit_input(sid,input,sid,false,0,-1,0));
        CHECK(encoder(sid) && encoder(sid)->tx.stats.rawQueued==1 && encoder(sid)->tx.anyInputBusy());
    }
    void command(uint32_t sid, const uint32_t *p) {
        const unsigned type=p[1], port=p[4];
        CHECK(locked && sid==m.fw.session);
        if (sid==encoderId && type==session::Start) reply(type,port,kHfiFwSuccess);
        if (sid!=encoderId && type==session::Buffers) {
            if (p[0]!=kHfiPacketBytes+16*sizeof(uint32_t)) { CHECK(false); return; }
            if (p[8]==session::Bitstream) {
                uint32_t buf[16];
                std::memcpy(buf,p+8,sizeof buf);
                buf[7]=buf[8]=buf[9]=buf[10]=0;
                reply(type,port,0,buf);
                reply(session::Settings,port,0);
            } else if (p[8]==session::Raw) raw.assign(p+8,p+24);
        }
        if (type!=session::Stop && type!=session::Close) return;
        CHECK((type==session::Close)==(port==0) && !md.completes && !md.releases);
        closePorts.push_back(port);
        if (fault==Fault::dropRaw && port==2) waitForOpen();
        if ((fault==Fault::dropRaw && port==2) || (fault==Fault::dropInput && port==1) ||
            (fault==Fault::dropClose && !port)) return;
        const bool refused=port ? rejectedPort(fault)==port : fault==Fault::badClose;
        uint32_t flags=refused ? kHfiFwSessionError : kHfiFwSuccess;
        if (fault==Fault::mixedRaw || fault==Fault::mixedInput) flags|=kHfiFwSuccess;
        reply(type,port,flags);
    }
};

static int closeWithWaiter(int (*close)(uint32_t), uint32_t sid) {
    std::atomic<bool> finished=false;
    int raced=0;
    uint32_t other=0;
    reading=returned=false;
    std::thread opener([&] {
        while (!reading && !finished) std::this_thread::yield();
        if (reading) raced=sm8750_video_native_open(&other);
        returned=true;
    });
    const int rc=close(sid);
    finished=true;
    opener.join();
    CHECK(reading && returned && raced==-45 && !other);
    return rc;
}

static void decode(Peer &peer, uint32_t sid, bool reused, uint32_t &iova, int &slot) {
    auto &m=peer.m;
    auto &b=gBringup;
    const auto fault=peer.fault;
    const uint64_t token=uint64_t(sid)<<32 | 1;
    // Profile 0 superframe from the vt_contract_host VP9 control.
    const uint8_t vpcc[]={1,0,0,0,0,51,0x82,1,1,1,0,0};
    const uint8_t au[]={0x80,0x49,0x83,0x42,0,1,0x86,0x11,0x22,0xc1,6,3,0xc1};
    codec::Config format;
    CHECK(codec::parseVp9(vpcc,sizeof vpcc,320,240,format));
    CHECK(!sm8750_video_native_prepare(sid,&format));
    CHECK(!sm8750_video_native_submit(sid,au,sizeof au,token,&format));
    CHECK(sm8750_video_native_zerocopy_init(sid));
    if (!decoder(sid)) { CHECK(false); return; }
    auto &owner=*decoder(sid);
    auto &lease=owner.lease;
    CHECK(owner.tx.r.psc==1 && owner.tx.r.ebd==1 && owner.tx.rawStarted && !owner.tx.r.error);
    const auto bytes=lease.layout.rawBytes();
    auto &md=peer.md;
    md.pa=m.nextArenaPa;
    md.bytes=bytes;
    CHECK(!sm8750_video_native_zerocopy_bind(sid,&md,0,bytes,&iova,&slot));
    CHECK(md.prepares==1 && md.retains==1 && slot>=0 && vsmmu::walk(b.tables,iova)==md.pa);
    const unsigned syncs=m.count("smmu bank-sync");
    md.onComplete=[&,syncs] {
        CHECK(locked && owner.tx.r.closed && owner.tx.r.stopRaw && owner.tx.r.stopInput);
        CHECK(!vsmmu::walk(b.tables,iova) && m.count("smmu bank-sync")>syncs);
    };
    CHECK(sm8750_video_native_raw_free_index(sid)==0);
    CHECK(!sm8750_video_native_raw_requeue(sid,0,iova,slot));
    if (peer.raw.size()!=16) { CHECK(false); return; }
    CHECK(peer.raw[2]==iova && lease.extSlots.anyInFlight());
    native::Frame frame;
    if (reused) {
        // Late work for the previous owner cannot close or deliver into the reused slot.
        const auto old=gPreviousNative.sid;
        const auto drops=b.router.dropped;
        CHECK(old && old!=sid && sm8750_video_native_close(old)==-22);
        peer.reply(session::Close,0,kHfiFwSuccess,nullptr,old);
        CHECK(sm8750_video_native_poll(sid,&frame)==1 && b.router.dropped==drops+1 && !owner.tx.r.closed);
    }
    if (fault==Fault::none) {
        peer.raw[7]=bytes;
        peer.raw[8]=uint32_t(token);
        peer.raw[9]=uint32_t(token>>32);
        peer.raw[10]=0;
        peer.reply(session::Buffers,2,0,peer.raw.data());
        CHECK(!sm8750_video_native_poll(sid,&frame) && frame.token==token && frame.zeroCopySlot==slot);
        CHECK(sm8750_video_native_close(sid)==-16 && peer.closePorts.empty() && !peer.md.releases && lease.extSlots.anyInFlight());
        CHECK(!sm8750_video_native_frame_release_ext(sid,&frame,0,-1,false) && !lease.extSlots.anyInFlight());
        CHECK(sm8750_video_native_frame_release_ext(sid,&frame,0,-1,false)==-22);
    } else if (fault==Fault::system) {
        m.reply(kHfiSysErrorBegin+1,kHfiFwSystemError,{});
        CHECK(sm8750_video_native_poll(sid,&frame)==kErrSysError && owner.tx.coreFatal);
    } else if (fault==Fault::smmu) {
        m.R(kSmmu+b.plan.cb()+vsmmu::kFsr)|=2;
        CHECK(sm8750_video_native_poll(sid,&frame)==kErrFault && owner.tx.coreFatal);
    } else if (fault==Fault::timeout) {
        CHECK(owner.tx.deadline>m.now && owner.tx.deadline!=UINT64_MAX);
        timeoutExpected=&owner;
        m.now=owner.tx.deadline;
        CHECK(sm8750_video_native_poll(sid,&frame)==kErrHfiTimeout && owner.tx.coreFatal && !timeoutExpected);
    } else if (fault==Fault::watchdog) {
        watchdogWake();
        CHECK(sm8750_video_native_poll(sid,&frame)==kErrWatchdog && owner.tx.coreFatal);
        CHECK(sm8750_video_native_enc_poll(peer.encoderId,nullptr)==kErrWatchdog);
    } else if (fault!=Fault::badStop) {
        // A repeated PSC fails this session only. badStop separately tests STOP as the first error.
        peer.reply(session::Settings,1,0);
        CHECK(sm8750_video_native_poll(sid,&frame)==kErrHfi && owner.tx.sessionRecoverable());
    }
    sm8750_video_native_cancel(sid);
}

static void runtimeTest(Run &x, Fault fault, bool encode=false) {
    auto &m=*x.m;
    auto &b=*x.b;
    Peer peer{m,fault};
    m.sessionPacket=[&](uint32_t id,const uint32_t *p){ peer.command(id,p); };
    const auto close=encode ? sm8750_video_native_enc_close : sm8750_video_native_close;
    const unsigned before=gSessions.serial;
    uint32_t sid=0;
    CHECK(sm8750_video_native_open(&sid)==kOk && gSessions.index(sid)==0 && gSessions.serial==before+1);
    uint32_t iova=0;
    int slot=-1;
    // Leave both owners active across the watchdog. The encoder starts before the decoder queues its RAW.
    const bool paired=fault==Fault::watchdog;
    if (paired) {
        uint32_t second=0;
        CHECK(!sm8750_video_native_open(&second) && gSessions.index(second)==1);
        peer.startEncoder(second);
    }
    if (encode) {
        peer.startEncoder(sid);
        if (fault==Fault::smmu) {
            m.R(kSmmu+b.plan.cb()+vsmmu::kFsr)|=2;
            CHECK(sm8750_video_native_enc_poll(sid,nullptr)==kErrFault);
        }
    } else {
        decode(peer,sid,before!=0,iova,slot);
    }
    const unsigned owners=paired ? 2 : 1;
    CHECK(gSessions.entries[0].phase==vload::Sessions::Running && b.leaseCount()==owners && b.budget.count==owners);
    if (fault==Fault::tlb) m.f.tlbStuck=true;
    const auto calls=m.calls;
    const auto start=m.now;
    const auto closeReads=m.reads, closeWrites=m.writes;
    const int rc=fault==Fault::dropRaw ? closeWithWaiter(close,sid) : close(sid);
    if (paired) {
        CHECK(sm8750_video_native_enc_close(peer.encoderId)==kErrWatchdog);
        CHECK(sm8750_video_native_enc_close(peer.encoderId)==-22);
        CHECK(gSessions.entries[1].phase==vload::Sessions::Poisoned && gEncoders[1] && gEncoders[1]->tx.anyInputBusy());
    }
    std::printf("VPU runtime %s fault %u sid %x close %d releases %u held %u elapsed-us %llu\n",
                encode?"encode":"decode",unsigned(fault),sid,rc,peer.md.releases,b.leaseCount(),
                static_cast<unsigned long long>(m.now-start));
    const auto reads=m.reads, writes=m.writes;
    CHECK(close(sid)==-22 && gSessions.index(sid)<0 && m.reads==reads && m.writes==writes);
    CHECK(m.calls==calls && m.fw.inits==1 && m.fw.authed && b.pst.on && b.dmaHeld && !m.dmaFrees);
    if (fault==Fault::system || fault==Fault::smmu || fault==Fault::timeout || fault==Fault::watchdog) {
        CHECK(peer.closePorts.empty() && m.reads==closeReads && m.writes==closeWrites);
        const int fatal=fault==Fault::system ? kErrSysError : fault==Fault::smmu ? kErrFault :
                        fault==Fault::timeout ? kErrHfiTimeout : kErrWatchdog;
        CHECK(rc==fatal);
    } else {
        std::vector<unsigned> expected{2,1,0};
        if (fault==Fault::dropRaw || rejectedPort(fault)==2) expected.resize(1);
        if (fault==Fault::dropInput || rejectedPort(fault)==1) expected.resize(2);
        CHECK(peer.closePorts==expected);
        if (fault==Fault::dropRaw || fault==Fault::dropInput || fault==Fault::dropClose) {
            // VideoSession::wait defaults to 1 s. EncSession::fail also waits 2 ms in dumpFwDiag for Q2.
            const auto elapsedMs=encode ? session::enc_hfi::kCmdWaitMs+2 : 1000;
            CHECK(rc==kErrHfiTimeout && m.now-start==elapsedMs*1000);
        } else if (fault==Fault::badClose || rejectedPort(fault)) CHECK(rc==kErrHfi);
        else if (fault==Fault::tlb) CHECK(rc==kErrSmmu);
        else CHECK(rc==kOk);
    }
    if (fault==Fault::none || fault==Fault::sessionError) {
        CHECK(!b.quarantineReason && !gDecoders[0] && !gEncoders[0] && !b.leaseCount() && !b.budget.count && m.arenas.empty());
        CHECK(gSessions.entries[0].phase==vload::Sessions::Idle && peer.md.releases==unsigned(!encode));
        if (!encode) {
            CHECK(peer.md.completes==1 && gPreviousNative.sid==sid && gPreviousNative.r.closed);
            CHECK(gPreviousNative.r.error==(fault==Fault::none ? kOk : kErrHfi));
        }
    } else {
        CHECK(rc && b.quarantineReason==rc && gSessions.entries[0].phase==vload::Sessions::Poisoned);
        CHECK(!peer.md.completes && !peer.md.releases && b.leaseCount()==owners && b.budget.count==owners && m.arenas.size()==owners);
        if (!encode && gDecoders[0]) {
            if (rejectedPort(fault)) {
                const auto &r=gDecoders[0]->tx.r;
                CHECK(r.stopRaw==(rejectedPort(fault)==1) && !r.stopInput && !r.closed);
                CHECK(r.errorType==(fault==Fault::badStop ? session::Stop : session::Settings));
            }
            auto &slots=gDecoders[0]->lease.extSlots;
            CHECK(slots.activeCount()==1 && slot>=0 && unsigned(slot)<slots.window.count);
            for (const auto &e : slots.entries) if (e.active) {
                auto *pin=static_cast<ZeroCopyPin *>(e.handle);
                CHECK(pin && pin->md==&peer.md && e.md==&peer.md && e.iova==iova);
            }
            if (fault==Fault::tlb) CHECK(slots.tlbFailures==1 && !vsmmu::walk(b.tables,iova));
            else CHECK(slots.anyInFlight() && vsmmu::walk(b.tables,iova)==peer.md.pa);
        } else CHECK(encode && gEncoders[0] && gEncoders[0]->lease.arena.cpu && gEncoders[0]->tx.anyInputBusy());
        uint32_t next=0;
        CHECK(sm8750_video_native_open(&next)==-45 && !next && gSessions.serial==before+owners);
        checkIsolated(x,rc);
        // Only the host model ends here. Do not run a release on behalf of a failed owner.
        if (gDecoders[0]) {
            for (auto &e : gDecoders[0]->lease.extSlots.entries)
                if (e.active) delete static_cast<ZeroCopyPin *>(e.handle);
            delete gDecoders[0];
            gDecoders[0]=nullptr;
        }
        for (unsigned i=0;i<owners;++i) { delete gEncoders[i]; gEncoders[i]=nullptr; }
    }
    quiet(m,"runtime session");
    m.sessionPacket={};
}

static void runtimeTests() {
    // Probe the lower-level off result separately. A failed native session must never enter this path.
    for (auto lost : {&Faults::notIdle, &Faults::lpiDeny, &Faults::cpuLpiStuck}) {
        Run x(6);
        CHECK(!x.go() && x.b->firstHfi && x.m->fw.authed);
        x.m->f.*lost=true;
        CHECK(x.b->teardown()==kErrOffCheck && x.b->pst.offWarnings && x.m->allOff());
        CHECK(!x.m->fw.authed && !x.b->routed.bank && x.b->dmaHeld && !x.m->dmaFrees);
        quiet(*x.m,"power-off without idle or low-power confirmation");
    }
    enabled=1;
    for (auto fault : {Fault::none,Fault::dropRaw,Fault::dropInput,Fault::dropClose,Fault::badStop,Fault::badClose,Fault::smmu}) {
        Run x(6);
        gIrisIrq={};
        machine=&x;
        gSessions={};
        reserveBoot();
        runtimeTest(x,fault,true);
    }
    for (auto fault : {Fault::sessionError,Fault::dropRaw,Fault::dropInput,Fault::dropClose,Fault::badStop,Fault::badClose,
                       Fault::tlb,Fault::system,Fault::smmu,Fault::timeout,Fault::watchdog,
                       Fault::failRaw,Fault::failInput,Fault::mixedRaw,Fault::mixedInput}) {
        Run x(6);
        gIrisIrq={};
        machine=&x;
        gSessions={};
        reserveBoot();
        if (fault==Fault::sessionError) runtimeTest(x,Fault::none);
        runtimeTest(x,fault);
        if (fault==Fault::sessionError) runtimeTest(x,Fault::none);
    }
}
