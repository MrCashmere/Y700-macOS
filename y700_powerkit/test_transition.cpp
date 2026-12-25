// SPDX-License-Identifier: BSD-2-Clause-Patent
// Unlike a mirrored TE/status mock, a write, the status and frame counter
// can each fail independently on either half of the display.
#include "SleepScanout.h"
#include <cassert>
#include <initializer_list>
#include <cstdio>
using namespace sm8750dpu::sleep_scanout;

struct Panel {
    State state;
    unsigned te = 3, active = 3, count = 3, frozen = 0, resetCounter = 0;
    unsigned stuckOn = 0, ignoreOff = 0, ignoreOn = 0;
    unsigned now = 0, lostAt = ~0u, writes = 0, badWrites = 0, startDelay = 0;
    uint32_t frames[2] = {0xfffffffeu, 0};
    uint32_t read(unsigned off) const {
        if (now >= lostAt) return ~0u;
        unsigned i = off/kIntfStride;
        assert(i < 2);
        switch (off%kIntfStride) {
        case kIntfTe: return (te>>i)&1;
        case kIntfStatus: return (active>>i)&1;
        case kIntfCountEn: return (count>>i)&1;
        case kIntfFrames: return frames[i];
        default: assert(false); return 0;
        }
    }
    void write(unsigned off,unsigned value) {
        assert(off%kIntfStride==kIntfTe);
        if (now >= lostAt) ++badWrites;
        ++writes;
        unsigned bit = 1u << (off/kIntfStride);
        if (value) {
            te |= bit & ~ignoreOn;
            if (!startDelay) active |= te & bit;
        } else {
            te &= ~(bit & ~ignoreOff);
            active &= ~(bit & ~stuckOn);
        }
    }
    void tick(unsigned us) {
        now += us;
        if (startDelay && now >= startDelay) active |= te;
        for (unsigned i=0;i<2;++i) {
            if (us==kConfirmWindowUs && (resetCounter & (1u<<i))) frames[i]=0;
            else if ((active & count & ~frozen) & (1u<<i)) ++frames[i];
        }
    }
    Outcome step(bool wake) {
        auto rd=[this](unsigned off){return read(off);};
        auto wr=[this](unsigned off,unsigned value){write(off,value);};
        auto delay=[this](unsigned us){tick(us);};
        return wake ? start(rd,wr,delay,state) : stop(rd,wr,delay,true,"open",state);
    }
};

int main() {
    unsigned checks=0, errors=0;
    auto check = [&](bool ok,const char *name) {
        ++checks;
        if (!ok) { std::printf("FAIL %s\n",name); ++errors; }
    };
    for (unsigned side : {1u,2u}) {
        Panel p;
        p.ignoreOff=side;
        auto ignored=p.step(false);
        check(!ignored.ok && !p.state.stopped && !ignored.unsafe && p.active==3,
              "TE remains enabled even though status fell");
        p=Panel{};
        p.stuckOn=side;
        p.ignoreOn=3^side;
        auto partial=p.step(false);
        check(!partial.ok && partial.unsafe && !p.state.stopped,"failed stop and one lost restore");
        p=Panel{};
        p.stuckOn=side;
        p.frozen=3^side;
        auto frozen=p.step(false);
        check(!frozen.ok && frozen.unsafe,"failed stop, restored TE but frozen peer");
        p=Panel{};
        p.stuckOn=side;
        auto undone=p.step(false);
        check(!undone.ok && !undone.unsafe && p.active==3 && p.te==3,"successful undo");
        p=Panel{};
        assert(p.step(false).ok);
        p.count &= ~side;
        check(!p.step(true).ok,"counter reset on wake");
        p=Panel{};
        p.count &= ~side;
        assert(p.step(false).ok);
        check(p.step(true).ok,"counter disabled at entry stays optional");
        p=Panel{};
        assert(p.step(false).ok);
        p.frozen=side;
        check(!p.step(true).ok,"frozen after cold wake");
#ifdef Y700_TM03
        p=Panel{};
        assert(p.step(false).ok);
        p.frames[0]=p.frames[1]=120;
        p.resetCounter=side;
        auto reset=p.step(true);
        check(!reset.ok && reset.unsafe,"reset is not progress on wake");
        p=Panel{};
        assert(p.step(false).ok);
        const unsigned link=side==1 ? 0 : 1;
        p.frames[link]=UINT32_MAX-1;
        p.frames[1-link]=120;
        check(p.step(true).ok && !p.frames[link] && p.frames[1-link]==122,"wrap on one live link");
        p=Panel{};
        p.frames[0]=p.frames[1]=120;
        p.stuckOn=side;
        p.resetCounter=3u^side;
        auto rollback=p.step(false);
        check(!rollback.ok && rollback.unsafe,"reset is not progress on undo");
#endif
    }
    for (unsigned when : {0u, 1000u, 12000u}) {
        Panel p;
        p.lostAt=when;
        auto result=p.step(false);
        check(!result.ok && result.unsafe && !p.badWrites,"stop with inaccessible registers");
        p=Panel{};
        assert(p.step(false).ok);
        p.lostAt=p.now+when;
        check(!p.step(true).ok && !p.badWrites,"wake with inaccessible registers");
    }
#ifdef Y700_TM03
    for (unsigned when : {0u,1000u,12000u}) {
        Panel idle;
        idle.te=idle.active=0;
        assert(idle.step(false).ok && idle.state.stopped && !idle.state.stoppedMask);
        idle.lostAt=idle.now+when;
        auto wake=idle.step(true);
        check(!wake.ok && wake.unsafe && !idle.writes && !idle.state.stopped,"idle wake loses MMIO");
        const auto now=idle.now;
        check(idle.step(true).ok && !idle.writes && idle.now==now,"duplicate idle wake is inert");
    }
    for (unsigned side : {1u,2u}) {
        Panel idle;
        idle.te=idle.active=0;
        assert(idle.step(false).ok);
        idle.resetCounter=side;
        idle.frames[0]=idle.frames[1]=120;
        auto wake=idle.step(true);
        check(!wake.ok && wake.unsafe && !idle.writes,"idle counter changed with TE and status clear");
    }
#endif
    Panel p;
    for (unsigned n=0;n<256;++n) {
        assert(p.step(false).ok);
        p.startDelay=p.now+((n%40)+1)*1000;
        check(p.step(true).ok,"repeated wake with delayed status or rollover");
        const auto writes=p.writes;
        check(p.step(true).ok && writes==p.writes,"duplicate wake is inert");
    }
    std::printf("dual scanout fault model: %u checks, %u failures\n",checks,errors);
    return errors!=0;
}
