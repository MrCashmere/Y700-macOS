// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "performance.hpp"
#include <cassert>
#include <cstdio>
#include <random>
using namespace soc;
struct Battery {
    bool clean=true;
    double load=12500;
    int64_t cycles=1,errors=0,timeouts=0,ucsi=0;
};
struct Rig {
    Policy policy;
    Sample x{{4,3,20,66,62,35},12};
    Battery m;
    int sec=0;
    Result tick(int n=1,Caps orig={}){
        Result r;
        while(n--){
            m.cycles=sec/5+1;
            r=policy.step(x,m,sec++,orig);
        }
        return r;
    }
};
struct IO{
    Caps v{};
    int reject=-1;
    bool get(int i,int &out){out=v[i];return true;}
    bool put(int i,int a){if(i==reject)return false;v[i]=a;return true;}
};
int main(){
    Rig resting;
    resting.x.r.idle=29.99;
    assert(resting.tick(10).mode==Ready);
    resting.x.r.idle=30;
    auto quiet=resting.tick(100);
    assert(quiet.mode==Baseline && quiet.candidate==limits[Still]);
    resting.x.peak=100;resting.x.r.cpu=12.5;
    assert(resting.tick().mode==BurstCpu);
    Rig a;
    assert(a.tick(5).mode==Baseline);
    assert(a.tick().mode==Ready);
    a.x.peak=100;a.x.r.cpu=12.5;
    auto x=a.tick();
    assert(x.balanced==limits[Still] && x.mode==BurstCpu);
    assert(a.tick().mode==BurstCpu);
    assert(a.tick().mode==Serial);
    a.x.r.cpu=90;
    assert(a.tick().mode==Parallel);
    a.x.r.gpu=92;
    assert(a.tick().mode==Mixed);
    a.x.r.cpu=4;
    assert(a.tick().mode==Mixed);
    assert(a.tick().mode==Graphics);
    a.x.r.gpu=3;a.x.peak=10;
    a.tick(7);a.x.r.gpu=80;
    assert(a.tick().mode==BurstGpu);
    a.x.r.cpuC=81;assert(a.tick().mode==Baseline);
    a.x.r.cpuC=77;assert(a.tick(2).mode==Baseline);
    assert(a.tick().mode==Graphics);
    a.x.r.skin=49;assert(a.tick().mode==Baseline && a.policy.ref.heat==2);
    a.x.r.skin=36;assert(a.tick(9).mode==Baseline && a.policy.ref.heat==2);
    puts("PASS idle, single, multicore, mixed, GPU, burst rearm and heat hysteresis");
    for(int i=0;i<9;i++){
        Rig r;r.tick(10);r.x.r.cpu=95;
        if(i==0)r.x.lowPower=true;
        if(i==1)r.x.screen=false;
        if(i==2)r.x.cooling=true;
        if(i==3)r.m.clean=false;
        if(i==4)r.m.errors++;
        if(i==5)r.m.timeouts++;
        if(i==6)r.m.ucsi++;
        if(i==7)r.m.load=18000;
        if(i==8)r.x.r.gpuC=75;
        auto y=r.tick();
        assert(y.mode==Baseline && y.candidate==y.balanced);
    }
    Rig b;b.tick(10);b.x.r.gpu=90;b.m.load=19000;
    assert(b.tick().mode==Baseline);b.m.load=16500;assert(b.tick(10).mode==Baseline);
    b.m.load=14000;assert(b.tick(9).mode==Baseline);assert(b.tick().mode==Graphics);
    b.sec+=4;assert(!b.tick().usable);assert(b.tick().mode==Baseline);
    b.x.peak=NAN;assert(!b.tick().usable);
    Rig stale;stale.tick(10);
    assert(stale.policy.step(stale.x,stale.m,10).mode==Ready);
    for(int i=11;i<15;i++) x=stale.policy.step(stale.x,stale.m,i);
    assert(x.mode==Baseline);
    puts("PASS power hysteresis, stale data, reset, thermal votes, screen and LPM");
    Rig transition;
    transition.tick(11);
    transition.x.r.cpu=100;transition.x.r.gpu=99;transition.x.peak=100;
    assert(transition.tick().mode==BurstBoth);
    transition.m.load=20000;
    assert(transition.tick().mode==Baseline); // even within the same refresh
    for(int i=0;i<25;i++) {
        auto z=transition.tick();
        assert(z.candidate==z.balanced);
    }
    assert(transition.policy.ref.level==LongBoth);
    Feedback fb;
    auto lag=[&](int c){return fb.consistent(limits[Still],{true,true,false},{1555200,c});};
    assert(lag(3801600) && lag(3801600) && lag(1401600));
    assert(lag(-1) && lag(-1) && !lag(-1));
    puts("PASS power step within a refresh, sustained fallback and ceiling feedback");
    Cores cores;Cores::Ticks t{};
    for(auto &c:t)c[0]=0xfffffff0;
    assert(cores.update(t,2)<0);
    for(auto &c:t)c[2]+=100;
    t[6][0]+=100;t[6][2]=0;
    assert(cores.update(t,2)==100);
    assert(cores.update(t,2)<0);
    for(auto &c:t)c[2]+=100;
    t[6][0]--;
    assert(cores.update(t,2)<0);
    IO io;Controller<IO> ctl(io);
    assert(ctl.start());io.reject=2;
    assert(!ctl.apply(table[BurstCpu]) && ctl.restore() && io.v==Caps{});
    io.reject=-1;
    assert(ctl.apply(table[Mixed]));io.v[0]=960000;
    assert(!ctl.apply(table[Parallel]) && !ctl.restore() && io.v==Caps({960000,0,0}));
    puts("PASS tick wrap, missing core, counter reset, interrupted write, external ownership");
    Rig f;std::mt19937 rng(830);
    for(int i=0;i<120000;i++){
        auto pc=[&]{return double(rng()%101);};
        f.x={{pc(),pc(),pc(),50+pc()*.5,48+pc()*.5,30+pc()*.22},pc()};
        f.m.clean=(rng()%8)!=0; f.m.load=9000+pc()*120;
        Caps c={2400000,2649600,525};
        auto y=f.tick(1,c);
        assert(y.usable);
        for(int k=0;k<3;k++)assert(y.candidate[k]>0 && y.candidate[k]<=c[k]);
        if(f.policy.ref.heat || !f.m.clean)assert(y.balanced==y.candidate);
    }
    puts("PASS 120000 seeded range and ownership checks");
}
