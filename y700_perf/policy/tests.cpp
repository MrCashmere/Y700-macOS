// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "balanced.hpp"
#include <string_view>
#include <vector>
static bool hasArg(std::string_view args,std::string_view token){
    size_t p=0;
    while((p=args.find_first_not_of(" \t\r\n",p))!=args.npos){
        auto end=args.find_first_of(" \t\r\n",p);
        if(args.substr(p,end-p)==token)return true;
        if(end==args.npos)break;
        p=end;
    }
    return false;
}
struct Power {
    double load=-1, pack=-1, discharge=-1, input=-1;
    int64_t errors=-1, cycles=-1, timeouts=-1, ucsi=-1;
    bool clean=false;
    Power()=default;
};
struct Window {
    int64_t errors=-1, cycles=-1, timeouts=-1,ucsi=-1,last=-1;
    bool ok=true;
    std::vector<double> watts;
    void add(const Power &p){
        if(errors<0){errors=p.errors;cycles=p.cycles;timeouts=p.timeouts;ucsi=p.ucsi;}
        ok=ok && p.clean && p.errors==errors && p.cycles>=last && p.timeouts==timeouts && p.ucsi==ucsi;
        last=p.cycles;
        watts.push_back(p.load/1000.);
    }
    double finish(const Power &p){
        if(!ok || watts.size()!=120 || p.cycles<=cycles)return -1;
        std::sort(watts.begin(),watts.end());
        return (watts[59]+watts[60])/2;
    }
};
#include <cassert>
#include "adreno830/A830Idle.h"
#include "board/Sm8750GpuInputs.h"

struct Mock {
    Caps regs{};
    int fail=-1,writes=0;
    bool get(int i,int &v){v=regs[i];return true;}
    bool put(int i,int v){if(i==fail)return false;regs[i]=v;++writes;return true;}
};
int main(){
    assert(hasArg("sm8750-policy=2 y7bl=2","y7bl=2") && hasArg("y7bl=2\tother=1","y7bl=2"));
    assert(!hasArg("xy7bl=2 y7bl=20","y7bl=2"));
    puts("PASS exact boot tokens including final argument");
    State st;
    Reading s{4,2,20,65,63,36};
    Caps c{};
    for(int i=0;i<3;i++)assert(st.step(s,c)==limits[Background]);
    assert(st.step(s,c)==limits[Still]);
    s.cpu=19;assert(st.step(s,c)==limits[Still]);
    s.idle=0;assert(st.step(s,c)==limits[Interactive]);
    s.cpu=88;
    for(int i=0;i<3;i++)assert(st.step(s,c)==limits[Interactive]);
    assert(st.step(s,c)==limits[Sustained]);
    s.cpu=4;
    for(int i=0;i<4;i++)assert(st.step(s,c)==limits[Sustained]);
    assert(st.step(s,c)==limits[Interactive]);
    s.cpuC=105.7;s.gpuC=95.7;s.skin=55.631;
    assert(st.step(s,c)==limits[Hot]);
    s={4,2,0,65,63,36};
    for(int i=0;i<9;i++)assert(st.step(s,c)==limits[Hot]);
    assert(st.step(s,c)==limits[Warm]);
    for(int i=0;i<10;i++)st.step(s,c);
    assert(st.heat==0);
    s.idle=-1;
    for(int i=0;i<20;i++)assert(st.step(s,c)==limits[Interactive]);
    s.idle=22;s.gpu=78;
    for(int i=0;i<8;i++)st.step(s,c);
    assert(st.level==Sustained);
    s.gpu=-1;
    assert(st.step(s,c)!=limits[Still]);
    puts("PASS quiet, interaction, missing HID, CPU/GPU duration and thermal hysteresis");
    Caps low{960000,1209600,222};
    for(int busy=0;busy<=100;busy+=5)for(int t=25;t<=106;t++){
        s={double(busy),double(100-busy),double(t%20),double(t),double(t-5),double(t/2)};
        assert(st.step(s,low)==low);
    }
    Mock io;
    Controller<Mock> ctl(io);
    assert(ctl.start());
    io.fail=2;
    assert(!ctl.apply(limits[Still]));
    assert(ctl.restore() && io.regs==c);
    io.fail=-1;
    assert(ctl.apply(limits[Hot]));
    int n=io.writes;
    assert(ctl.apply(limits[Hot]) && n==io.writes);
    io.regs[1]=1209600;
    assert(!ctl.apply(limits[Still]));
    assert(!ctl.restore() && io.regs==Caps({0,1209600,0}));
    io.regs=low;
    assert(ctl.start() && !ctl.apply(limits[Hot]) && io.regs==low);
    puts("PASS tighter existing limits, partial write, readback, no-op, rollback and external changes");
    for(int fault=0;fault<6;++fault){
        Window w; Power p;
        p.load=6500;p.clean=true;p.errors=4111;p.timeouts=0;p.ucsi=0;
        for(int i=0;i<120;i++){
            p.cycles=fault==1 ? 100 : 100+i;
            if(i==60){
                if(fault==2)++p.errors;
                if(fault==3)++p.ucsi;
                if(fault==4)++p.timeouts;
                if(fault==5)p.clean=false;
            }
            w.add(p);
        }
        assert(w.finish(p)==(fault ? -1 : 6.5));
    }
    puts("PASS synthetic power, stale telemetry, source and counter faults");
    constexpr uint32_t ddr[]=SM8750_GPU_DDR_KBPS;
    uint32_t rate=0;
    auto minLevel=A830IdleScanoutLevel(ddr,SM8750_GPU_DDR_KBPS_COUNT,1904,3040,4,120,2000,&rate);
    assert(minLevel==4 && rate==2778316 && ddr[7]==10687500 && ddr[8]==12449218);
    printf("PASS model only: Y700 120Hz %u kB/s, 2x minimum L%u, L7 %.2fx, L8 %.2fx\n",rate,minLevel,ddr[7]/double(rate),ddr[8]/double(rate));

    for(int mask=1;mask<4;++mask){
        State policy;
        Reading full{mask&1 ? 96. : 16.,mask&2 ? 97. : 2.,30,70,68,35};
        full.elevated=true;
        for(int i=0;i<11;++i) {
            policy.step(full,{});
            assert(policy.level==(i<3?Interactive:Sustained));
        }
        auto expected=mask==1 ? LongCpu : mask==2 ? LongGpu : LongBoth;
        assert(policy.step(full,{})==limits[expected]);
        assert(policy.step(full,low)==low);
        full.idle=0;
        assert(policy.step(full,{})==limits[Sustained]);
        full.idle=30;
        for(int i=0;i<12;i++)policy.step(full,{});
        full.cpuC=96;
        assert(policy.step(full,{})==limits[Hot]);
        full.cpuC=70;full.gpu=full.cpu=65;
        for(int i=0;i<3;i++)policy.step(full,{});
        assert(policy.level==expected);
        full.gpu=full.cpu=60;
        for(int i=0;i<3;i++)policy.step(full,{});
        assert(policy.level==Sustained);
        full.cpu=full.gpu=95;
        for(int i=0;i<11;i++)policy.step(full,{});
        policy.resetHolds();
        policy.step(full,{});
        assert(policy.level==Sustained);
        full.idle=-1;
        for(int i=0;i<20;i++)policy.step(full,{});
        assert(policy.level==Sustained);
    }
    puts("PASS sustained CPU/GPU/both, HID exit, hysteresis, gaps, heat and stricter limits");

    for(int fault=0;fault<9;fault++){
        PowerGate gate;
        Power p;p.clean=true;p.load=20000;p.errors=100;p.cycles=60;p.timeouts=0;p.ucsi=0;
        for(int i=0;i<=6;i++){
            p.cycles++;
            assert(gate.update(p,i)==(i>=3));
        }
        if(fault==0)p.clean=false;
        if(fault==1)p.errors++;
        if(fault==2)p.timeouts++;
        if(fault==3)p.ucsi++;
        if(fault==4)p.cycles--;
        if(fault==5)p.load=NAN;
        if(fault<=6)assert(!gate.update(p,fault==6?15:7));
        if(fault==7){
            p.load=14500;
            for(int i=1;i<=4;i++){p.cycles++;assert(gate.update(p,6+i)==(i<2));}
        }
        if(fault==8){
            p.load=17000;
            for(int i=1;i<=5;i++){p.cycles++;assert(gate.update(p,6+i));}
        }
    }
    // Battery refresh every 5 s, daemon sampling every 1 s. Identical readings
    // must not count as independent high/low observations.
    {
        PowerGate gate;
        Power p;p.clean=true;p.load=20000;p.errors=2;p.timeouts=p.ucsi=0;
        for(int i=0;i<=25;i++) {
            p.cycles=i/5;
            if(i>=16)p.load=14000;
            assert(gate.update(p,i)==(i>=15 && i<25));
        }
        p.load=20000;
        for(int i=26;i<=45;i++) {
            p.cycles=i/5;
            assert(gate.update(p,i)==(i>=40));
        }
        assert(!gate.update(p,54));
    }
    State gaming;
    Reading intense{96,97,0,70,65,36};
    for(int i=0;i<30;i++)gaming.step(intense,{});
    assert(gaming.level==Sustained);
    intense.elevated=true;
    assert(gaming.step(intense,{})==Caps({2745600,2841600,660}));
    intense.elevated=false;
    assert(gaming.step(intense,{})==limits[Sustained]);
    puts("PASS 18/15 W discharge gate, bad counters, stale data, normal power and continuous interaction");
}
