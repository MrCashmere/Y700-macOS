// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "balanced.hpp"

// External ceilings only. Neither maximum nor demand implies actual clock.
namespace soc {
enum Mode { Baseline, Ready, BurstCpu, BurstGpu, BurstBoth, Serial, Parallel, Graphics, Mixed };
constexpr const char *modeName[]={"baseline","ready","cpu-burst","gpu-burst","mixed-burst","one-core","cpu","gpu","mixed"};
constexpr Caps table[]={
    {0,0,0}, {2400000,2438400,342},
    {3321600,4089600,734}, {2745600,3321600,967}, {3072000,3801600,900},
    {3072000,3801600,734}, {3072000,3532800,734},
    {2745600,3072000,900}, {2918400,3321600,832}
};
struct Sample {
    Reading r{};
    double peak=-1;
    bool lowPower=false, cooling=false, screen=true;
    bool valid() const {
        return r.cpu>=0 && r.cpu<=100 && r.gpu>=0 && r.gpu<=100 &&
            peak>=0 && peak<=100 && r.idle>=0 && std::isfinite(r.idle) &&
            r.cpuC>=0 && r.cpuC<=150 && r.gpuC>=0 && r.gpuC<=150 &&
            r.skin>=0 && r.skin<=100;
    }
};
struct Result {
    Caps balanced{},candidate{};
    Mode mode=Baseline;
    const char *reason="invalid";
    bool usable=false;
};
struct Policy {
    State ref{};
    PowerGate gate{};
    bool cpu=false,gpu=false,one=false,armed=true,limited=false;
    int offCpu=0,offGpu=0,offOne=0,lightTicks=0,burst=0,stable=0;
    int64_t fresh=-1;
    int margin=0;
    double last=-1;
    void resetLoad(){
        cpu=gpu=one=false; offCpu=offGpu=offOne=lightTicks=burst=0;
        armed=true; ref.resetHolds();
    }
    static void latch(bool &on,int &off,bool high,bool low){
        if(high){on=true;off=0;}
        else if(low){if(++off>=2){on=false;off=0;}}
        else off=0;
    }
    template<class Meter> Result step(Sample s,const Meter &m,double now,Caps original={}){
        Result out;
        const bool timing=last<0 || (now-last>=0.5 && now-last<=1.75);
        last=now;
        if(!s.valid() || !timing || !std::isfinite(now) || now<0) {
            resetLoad();gate={};watch={};stable=margin=0;fresh=-1;
            return out;
        }
        // Keep the reference load monitor's exact arming rules.
        const bool monitor=s.r.cpu>=62 || s.r.gpu>=62 || ref.cpuHold.on || ref.gpuHold.on;
        if(!monitor)gate={};
        s.r.elevated=monitor && gate.update(m,now);
        out.candidate=out.balanced=ref.step(s.r,original);out.usable=true;
        auto fallback=[&](const char *why){
            out.reason=why;burst=0;
            return out;
        };
        // Validate battery readings independently of total CPU utilization.
        // A single new high reading ends extra headroom, even before V2 engages.
        watch.update(m,now);
        if(watch.stamp<0){fresh=-1;stable=0;}
        else if(m.load>=18000){limited=true;stable=0;fresh=watch.cycles;}
        else if(watch.cycles!=fresh){
            fresh=watch.cycles;
            if(!limited || m.load<=15000) {
                stable=std::min(2,stable+1);
                if(stable==2)limited=false;
            } else stable=0;
        }
        const bool activeBefore=cpu || gpu || one;
        latch(cpu,offCpu,s.r.cpu>=45,s.r.cpu<32);
        latch(gpu,offGpu,s.r.gpu>=65,s.r.gpu<45);
        latch(one,offOne,s.peak>=82,s.peak<55);
        const bool active=cpu || gpu || one;
        if(!active){burst=0;if(++lightTicks>=6){armed=true;lightTicks=6;}}
        else lightTicks=0;
        if(!s.screen || s.lowPower || s.cooling || ref.heat){margin=0;return fallback("system");}
        if(s.r.cpuC>=80 || s.r.gpuC>=75 || s.r.skin>=42)margin=0;
        else if(s.r.cpuC<=78 && s.r.gpuC<=73 && s.r.skin<=41)margin=std::min(3,margin+1);
        else if(margin<3)margin=0;
        if(stable<2 || watch.stamp<0 || limited || s.r.elevated) return fallback("power");
        if(margin<3)return fallback("margin");
        if(active && !activeBefore && armed) {burst=2;armed=false;}
        if(!active) {
            if(ref.level!=Still)return fallback("ordinary");
            // Protect the 200 ms CPU input floor briefly, then keep V2's
            // original idle ceiling even if a background timer wakes a core.
            if(s.r.idle>=30)return fallback("quiet");
            out.mode=Ready;
        } else if(burst>0) {
            --burst;
            out.mode=gpu ? (cpu ? BurstBoth : BurstGpu) : BurstCpu;
        } else {
            out.mode=gpu ? (cpu ? Mixed : Graphics) : (cpu ? Parallel : Serial);
        }
        out.reason="profile";
        out.candidate=table[out.mode];
        for(size_t i=0;i<3;i++)
            if(original[i]>0) out.candidate[i]=std::min(out.candidate[i],original[i]);
        return out;
    }
    PowerGate watch{};
};

struct Feedback {
    int delayed=0;
    bool consistent(Caps requested,const std::array<bool,3>& owned,
                    std::array<int64_t,2> ceiling){
        bool lag=false;
        for(int d=0;d<2;d++)
            if(owned[d] && (ceiling[d]<=0 || ceiling[d]>requested[d]))lag=true;
        delayed=lag ? delayed+1 : 0;
        return delayed<3;
    }
};

struct Cores {
    using Ticks=std::array<std::array<uint32_t,4>,8>;
    Ticks before{};
    bool primed=false;
    double update(const Ticks &cur,unsigned idleIndex) {
        auto prev=before;before=cur;
        if(!primed){primed=true;return -1;}
        double peak=0;
        for(unsigned c=0;c<8;c++) {
            uint64_t total=0,idle=0;
            for(unsigned k=0;k<4;k++){
                uint32_t delta=cur[c][k]-prev[c][k];
                if(delta>1000000)return -1;
                total+=delta;
                if(k==idleIndex)idle=delta;
            }
            if(!total || idleIndex>=4)return -1;
            peak=std::max(peak,100.*(total-idle)/total);
        }
        return peak;
    }
};
}
