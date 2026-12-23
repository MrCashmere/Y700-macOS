// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#define Y700_SE5_MODEL
#include "Ptn3222.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <thread>
#include <atomic>
using Ptn=y700::Ptn3222;
using Guard=y700::Se5Guard;
static std::atomic<unsigned> sleeps;
extern "C" {
unsigned y700_se5_active=0;
void IOSleep(unsigned ms) { assert(ms==1); ++sleeps; std::this_thread::yield(); }
}

using Bytes=std::array<uint8_t,4>;
constexpr Bytes original={0x31,0x12,0x45,0xa7}, tuned={0x40,0x22,0x65,0x03};
struct Model {
    uint8_t address=0, id=0xa2;
    Bytes now=original;
    unsigned step=0,fail=0,reads=0,writes=0;
    bool lostAck=true, wrongRead=false;
    unsigned pos(uint8_t reg) {
        switch(reg) {
            case 6:return 0;
            case 7:return 1;
            case 8:return 2;
            case 10:return 3;
        }
        assert(false); return 0;
    }
    void check(const Guard &g) const {
        assert(g.held && address==0x4f);
        Guard rival(0);
        assert(!rival.held);
    }
    bool readReg(const Guard &g,uint8_t reg,uint8_t &v) {
        check(g);
        ++reads;
        v=reg==0x13?id:now[pos(reg)];
        if (++step!=fail) return true;
        if (!wrongRead) return false;
        v^=1; return true;
    }
    bool writeReg(const Guard &g,uint8_t reg,uint8_t v) {
        check(g);
        assert(id==0xa2 && reads>=5);
        ++writes;
        bool ok=++step!=fail;
        if (ok || lostAck) now[pos(reg)]=v;
        return ok;
    }
};
static void normal() {
    Model io;
    Ptn p;
    for(unsigned i=0;i<10;++i) {
        assert(p.switchMode(io,true)==Ptn::ready && p.dirty==15 && io.now==tuned);
        assert(p.switchMode(io,false)==Ptn::restored && !p.dirty && io.now==original);
        assert(p.switchMode(io,false)==Ptn::idle);
    }
    io.now=tuned;
    assert(p.switchMode(io,true)==Ptn::ready && !p.dirty && io.writes==80);
    io.now[1]=original[1];
    assert(p.switchMode(io,true)==Ptn::ready && p.dirty==2 && io.writes==81);
    assert(p.switchMode(io,false)==Ptn::restored && io.now[1]==original[1]);
}
static void faults() {
    for(unsigned id=0;id<256;++id) if(id!=0xa2) {
        Model io;
        Ptn p;
        io.id=uint8_t(id);
        assert(p.switchMode(io,true)==Ptn::unknownId);
        assert(!io.writes && io.step==1 && !p.dirty);
    }
    // Every transfer in prepare, including a NACK after a write committed.
    for(unsigned step=1;step<=13;++step) for(bool lost:{true,false}) {
        Model io;
        Ptn p;
        io.fail=step; io.lostAck=lost;
        auto result=p.switchMode(io,true);
        assert(result==(step==1 ? Ptn::noId : step<=5 ? Ptn::snapshot :
                         step%2==0 ? Ptn::program : Ptn::verify));
        assert(!p.dirty && io.now==original);
        if(step<=5) assert(!io.writes);
    }
    for(unsigned step:{7,9,11,13}) {
        Model io;
        Ptn p;
        io.fail=step; io.wrongRead=true;
        assert(p.switchMode(io,true)==Ptn::verify && !p.dirty && io.now==original);
    }
    // Every transfer in restore. A second request completes pending work.
    for(unsigned step=1;step<=13;++step) {
        Model io;
        Ptn p;
        assert(p.switchMode(io,true)==Ptn::ready);
        io.fail=io.step+step;
        assert(p.switchMode(io,false)==Ptn::restorePending && p.dirty);
        assert(p.switchMode(io,false)==Ptn::restored && !p.dirty && io.now==original);
    }
    Model io;
    Ptn p;
    assert(p.switchMode(io,true)==Ptn::ready);
    io.id=0x00;
    assert(p.switchMode(io,false)==Ptn::restorePending && io.writes==4 && p.dirty==15);
    io.id=0xa2; io.now[1]=0xff; // firmware touched a programmed byte
    assert(p.switchMode(io,false)==Ptn::restorePending && io.now[1]==0xff && p.dirty==2);
    assert(p.switchMode(io,true)==Ptn::restorePending && io.now[1]==0xff);
    io.now[1]=tuned[1];
    assert(p.switchMode(io,false)==Ptn::restored && io.now==original);
}
static void arbitration() {
    {
        Guard fsa(0);
        assert(fsa.held);
        Model io;
        Ptn p;
        assert(p.switchMode(io,true)==Ptn::busy && !io.step && sleeps==20);
        Guard retry(0);
        assert(!retry.held);
    }
    std::atomic<unsigned> inside=0;
    auto useBus=[&]() {
        unsigned completed=0;
        for(unsigned attempt=0;attempt<100000 && completed<200;++attempt) {
            Guard lock;
            if (!lock.held) continue;
            assert(inside.fetch_add(1)==0);
            std::this_thread::yield();
            ++completed;
            assert(inside.fetch_sub(1)==1);
        }
        assert(completed==200);
    };
    std::thread other(useBus);
    useBus();
    other.join();
    assert(!y700_se5_active);
}
int main() {
    normal(); faults(); arbitration();
    std::puts("PASS PTN3222 10 loans, 255 foreign IDs, 43 transfer/readback faults, reclaim, SE5 exclusion");
}
