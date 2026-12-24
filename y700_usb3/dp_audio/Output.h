// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "DpAudio.h"

namespace y700dpa {
// The hardware owners supply one immutable snapshot under their existing
// locks. EDID, trained link and generation must come from the same hotplug.
struct Resources {
    Link link{};
    const uint8_t *edid=nullptr;
    size_t bytes=0;
    uint64_t dspGeneration=0;
    int16_t *playback=nullptr;  // pcmAt(0), never the capture half
    bool dpHeld=false, playbackExclusive=false, pcmMapped=false, awake=false;
};

template<class Hal> class Output {
    class Loan {
        enum : unsigned { idle, offered, taken, retiring };
        unsigned state=idle;
        Hal &hal;
        uint64_t generation=0;
        unsigned load() const { return __atomic_load_n(&state,__ATOMIC_ACQUIRE); }
        bool exchange(unsigned from,unsigned to) {
            return __atomic_compare_exchange_n(&state,&from,to,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
        }
    public:
        explicit Loan(Hal &h):hal(h) {}
        bool offer(const Resources &r) {
            if (!r.dpHeld || !r.playbackExclusive || !r.pcmMapped || !r.playback ||
                !r.awake || !r.dspGeneration || !r.link.valid() || load()!=idle) return false;
            generation=r.dspGeneration;
            return exchange(idle,offered);
        }
        bool tryPin(const Link &,const Buffer &) { return exchange(offered,taken); }
        bool current(const Link &l) {
            return load()==taken && hal.current(l.generation,generation);
        }
        bool accessible(const Link &l) {
            return load()>=taken && hal.linkClocked(l.generation);
        }
        bool unpin(const Link &) {
            return exchange(taken,idle) || exchange(retiring,idle);
        }
        bool withdraw() {
            for (;;) {
                auto s=load();
                if (s==idle || s==retiring) return s==idle;
                if (s==offered) { if (exchange(offered,idle)) return true; }
                else if (exchange(taken,retiring)) return false;
            }
        }
        uint32_t rd(uint64_t addr) {return hal.rd(addr);}
        void wr(uint64_t addr,uint32_t v) {hal.wr(addr,v);}
        bool clean(const void *data,unsigned bytes) {return hal.clean(data,bytes);}
        bool dspGone(const Link &) {return hal.dspGone(generation);}
    } loan;
    Endpoint<Loan> worker;
public:
    explicit Output(Hal &hal):loan(hal),worker(loan) {}
    // The producer serializes start() against DP mode and output changes.
    bool start(const Resources &r,Sm8750OutputSink source,int percent,bool muted) {
        if (worker.state()!=Phase::idle || !loan.offer(r)) return false;
        bool started=worker.start(r.link,r.edid,r.bytes,{r.playback,pcmIova,playbackBytes},
                                  source,percent,muted);
        if (!started && worker.state()==Phase::idle) loan.withdraw();
        return started;
    }
    // Only withdraw may run on another thread. A false result means the
    // original DP clock/mapping and playback window still protect cleanup.
    bool withdraw() {return loan.withdraw();}
    void stop() {worker.stop();}
    void volume(int percent,bool muted) {worker.volume(percent,muted);}
    Phase state() const {return worker.state();}
    Error failure() const {return worker.failure();}
    bool needsDspRecovery() const {return worker.needsDspRecovery();}
    bool recovered() {return worker.recovered();}
    unsigned next(Packet &p,uint64_t ms,uint64_t ticks) {return worker.next(p,ms,ticks);}
    bool receive(const uint8_t *p,unsigned n,uint64_t ticks) {return worker.receive(p,n,ticks);}
    void sendFailed() {worker.sendFailed();}
};
} // namespace y700dpa
