// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Host interfaces for the staged thermal service. No hardware or shutdown calls.
#include "PmicAdc.h"
#include "ErhaiThermalConnectors.h"
#include "ThermalEnvelope.h"
#include "EldenThermal.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <thread>
using namespace sm8750thermal;

using IOSimpleLock = bool;
void IOSimpleLockLock(bool *l) { assert(!*l); *l = true; }
void IOSimpleLockUnlock(bool *l) { assert(*l); *l = false; }
void IOLog(const char *,...) {}
#include "test_poll.inc"
#include "Connector.inc"

struct Service {
    struct {
        adc::Err stopped = adc::Err::none;
        uint16_t codes[2]{0x8000,0x2000};
        unsigned calls[2]{};
        unsigned xoCalls=0, skinCalls=0;
        uint16_t xoCode=0x2000;
        adc::Err convert(const adc::ChannelDesc &c,adc::Reading &r) {
            if (&c==&adc::xo || &c==&adc::skin) {
                const bool xo = &c==&adc::xo;
                ++(xo ? xoCalls : skinCalls);
                r.code = xo ? xoCode : 0x2000;
                return adc::scale(c,r);
            }
            const auto i = &c - adc::connectors;
            assert(i==0 || i==1);
            ++calls[i];
            r.code = codes[i];
            return adc::scale(c,r);
        }
    } adc;
    adc::Err connectorErr[2]{};
    bool adcReady = false;
    unsigned removed = 0;
    void removeProperty(const char *key) { assert(!strcmp(key,"usb2-connector-mC")); ++removed; }
    void setProperty(const char *,const char *) {}
    int raw = -1, peak = -2049;
    unsigned peakWrites = 0, rawWrites = 0, speedWrites = 0, speed = 0;
    int floorMode=-1, upUs=-1, downUs=-1;
    void setProperty(const char *name,uint64_t v,unsigned) {
        if (!strcmp(name,"cpu-interactive-floor-mode")) floorMode=int(v);
        if (!strcmp(name,"cpu-up-rate-limit-us")) upUs=int(v);
        if (!strcmp(name,"cpu-down-rate-limit-us")) downUs=int(v);
        if (!strcmp(name,"thermal-raw-state")) { raw=int(v); ++rawWrites; }
        if (!strcmp(name,"hottest-cpu-deci-c")) { peak=int(v); ++peakWrites; }
        if (!strcmp(name,"cpu-speed-limit")) { speed=unsigned(v); ++speedWrites; }
        if (!strcmp(name,"thermal-state") && v==3) {
            assert(throttles[0]==criticalReports+1 && throttles[1]==criticalReports+1);
            ++criticalReports;
        }
    }
    void setProperty(const char *,bool) {}
#include "Reader.inc"

    struct Sensor {
        bool base = false;
        int temp = 0;
        bool single = false;
        uint32_t read(unsigned reg) {
            return (1u<<21) | (uint32_t(single && reg!=0xa4 ? 250 : temp)&0xfff);
        }
    } tm[4];
    int hottestDeciC[3]{};
    scmi::Domain domains[2]{};
    Service() {
        for (unsigned d=0;d<2;++d) {
            domains[d].count = 11;
            for (unsigned i=0;i<11;++i) domains[d].levels[i].khz=1000+100*i;
            zones.setMaxState(d,10);
        }
    }
    struct Timer {
        unsigned requests = 0;
        void setTimeoutMS(unsigned n) { assert(n==100 || n==1000); requests+=n==1000; }
    } clock, *timer = &clock;
    envelope::Zones zones;
    bool halting = false;
    unsigned throttles[2]{}, parked = 0, requests = 0, criticalReports = 0;
    unsigned level[2]{}, state[2]{};
    void scaleCpu(unsigned d,unsigned ceiling,unsigned cooling,uint64_t now,bool urgent) {
        assert(d<2 && now==80);
        if (urgent) { assert(!ceiling && !cooling); ++throttles[d]; }
        level[d]=ceiling;
        state[d]=cooling;
    }
    void adreno830_dcvs_park() { ++parked; }
    unsigned shutdownCall = 9;
    void thread_call_enter(unsigned token) { assert(token==9 && parked); ++requests; }
    uint64_t mach_absolute_time() { return 80; }
    int publishedThermalState = -1;
    unsigned publishedWarningLevel = UINT32_MAX, publishedSpeedLimitPct = 0;
    int symThermalWarning = 1, symCpuPowerLimits = 2;
    unsigned onlineCpuCount = 8;
    uint64_t polls = 0;
    IOPMrootDomain root;
    IOPMrootDomain *getPMRootDomain() { return &root; }
    void applyClassPolicy() {}
    void messageClients(int kind,char *key) { assert(kind==kIOMessageServicePropertyChange && !strcmp(key,"thermal-state")); }
#include "Poll.inc"
    void tick(uint64_t ms) { uptime=ms; poll(); assert(!zones.inTick); }
};

static void channels() {
    using namespace adc;
    static_assert(sizeof(connectors)/sizeof(*connectors)==2);
    const uint8_t found[kConfigBytes] = {0,0,0,0xc3,0,0,0};
    const uint8_t commands[][7] = {{7,128,1,0xd7,128,0x47,2}, {1,128,1,0xdb,128,0x47,2}};
    for (unsigned i=0; i<2; ++i) {
        const auto &c = connectors[i];
        uint8_t bytes[kConfigBytes];
        commandBytes(c,found,bytes);
        assert(!memcmp(bytes,commands[i],sizeof(bytes)));
        const uint32_t limit = i ? 16384 : 65535;
        assert(c.fullScale()==limit);
        int previous = INT32_MAX;
        for (uint32_t code=0; code<=65535; ++code) {
            Reading r{};
            r.code = uint16_t(code);
            const auto status = scale(c,r);
            if (!code) assert(status==Err::shorted);
            else if (i && code==0x8000) assert(status==Err::invalidData);
            else if (i && code>0x8000) assert(status==Err::shorted);
            else if (code>=limit) assert(status==Err::open);
            else {
                assert(status==Err::none && r.ohms==uint64_t(code)*100000/(limit-code));
                assert(r.milliC<=previous);
                previous = r.milliC;
            }
        }
    }
    Service device;
    device.adcReady = true;
    uptime = 99;
    int32_t reading = 0;
    uint64_t stamp = 0;
    assert(sm8750_thermal_connector("usb1-connector",&reading,&stamp)==-61);
    assert(sm8750_thermal_connector("battery-connector",&reading,&stamp)==-2);
    bool guard = false;
    connectorLock = &guard;
    device.readConnectors();
    assert(!sm8750_thermal_connector("usb1-connector",&reading,&stamp) && reading==25599 && stamp==99);
    assert(!sm8750_thermal_connector("usb2-connector",&reading,&stamp) && reading==25600);
    device.adc.codes[1] = 0x8000;
    device.readConnectors();
    device.adc.codes[1] = 0x2000;
    device.readConnectors();
    assert(sm8750_thermal_connector("usb2-connector",&reading,&stamp)==-61);
    assert(device.removed==1 && device.adc.calls[1]==2 && device.adc.calls[0]==3 && !guard);
    connectorLock = nullptr;
}

static void trips() {
    using namespace envelope;
    auto threshold = [](erhai::Trip t,int enter,int gap) {
        TripState s;
        assert(!s.crosses(t,enter-1) && s.crosses(t,enter));
        s.reached = true;
        assert(!s.crosses(t,enter-gap) && s.crosses(t,enter-gap-1));
    };
    threshold(erhai::cpuPassive,85000,5000);
    threshold(erhai::gpuPassive,85000,5000);
    threshold(erhai::xoPassive0,52000,4000);
    threshold(erhai::xoPassive1,56000,4000);
    threshold(erhai::xoHot,75000,0);
    threshold(erhai::tsensHot,110000,5000);
    for (unsigned d=0; d<3; ++d) {
        Zones z;
        z.setMaxState(d,15);
        auto &sensor = z.tsens[d][1];
        z.sample(sensor,84999,0);
        assert(!sensor.anyPassiveReached() && !z.cdev[d].state);
        z.sample(sensor,85000,1);
        assert(sensor.anyPassiveReached() && z.cdev[d].state);
        z.sample(sensor,80000,2);
        assert(sensor.anyPassiveReached());
        z.sample(sensor,79999,3);
        assert(!sensor.anyPassiveReached());
    }
    for (unsigned c=0;c<4;++c) {
        Service dev;
        dev.tm[c].base = true;
        dev.tm[c].temp = 1249;
        dev.tick(100);
        assert(!dev.halting && !dev.parked && !dev.requests);
        dev.tm[c].temp = 1250;
        for (unsigned n=1; n<=2; ++n) {
            const auto peaks=dev.peakWrites, raw=dev.rawWrites, speeds=dev.speedWrites;
            dev.tick(100+n*100);
            assert(dev.halting && dev.parked==n && dev.requests==1 &&
                   dev.clock.requests==n && dev.criticalReports==n);
            assert(dev.publishedThermalState==3 && dev.root.speed==50 && sm8750_thermal_state==3);
            assert(dev.peakWrites==peaks+1 && dev.peak==1250);
            assert(dev.rawWrites==raw+1 && dev.raw==3);
            assert(dev.speedWrites==speeds+1 && dev.speed==50);
        }
    }
}

static void cycle() {
    Service d;
    d.tm[1] = {true,849};
    d.tick(1000);
    assert(d.state[1]==0 && d.root.speed==100);
    d.tm[1].temp=850;
    d.tick(1100);
    fprintf(stderr,"crossing: state %u, ceiling %u, shared %d, OS %d, speed %u\n",
            d.state[1],d.level[1],sm8750_thermal_state,d.publishedThermalState,d.root.speed);
    assert(d.state[1]==1 && d.level[1]==9 && sm8750_thermal_state==1);
    assert(d.raw==1 && d.publishedThermalState==0 && d.root.speed==100 && d.root.warning==0);
    d.tick(4099);
    assert(d.publishedThermalState==0 && d.state[1]==1);
    d.tick(4100);
    assert(d.publishedThermalState==1 && d.root.speed==95 && d.root.warning==5);
    d.tm[1].temp=550;
    d.tick(4400);
    assert(d.raw==0 && !sm8750_thermal_state && d.publishedThermalState==1 && d.level[1]==10);
    d.tick(9399);
    assert(d.publishedThermalState==1);
    d.tick(9400);
    assert(!d.publishedThermalState && !d.root.warning);
    d.tm[1].temp=1100;
    d.tick(9500);
    assert(d.raw==2 && d.publishedThermalState==2 && sm8750_thermal_state==2);
    d.resetPressure();
    assert(sm8750_thermal_state==-1 && !d.pressureFilter.pending &&
           d.pressureFilter.published==envelope::Stage::Nominal);
    Service gpu;
    gpu.tm[2]={true,850};
    rejectGpu=true;
    gpu.tick(1000);
    assert(parkedGpu==900 && requestedGpu==900 && !gpu.gpuVote.acceptedKhz);
    assert(gpu.raw==1 && gpu.publishedThermalState==0);
    rejectGpu=false;
    gpu.tick(1100);
    assert(gpu.gpuVote.acceptedKhz==900 && !gpu.publishedThermalState);
}

static void xoPressure() {
    Service d;
    d.adcReady = true;
    for (uint16_t code=1; code<adc::xo.fullScale(); ++code) {
        adc::Reading r{};
        r.code=code;
        if (adc::scale(adc::xo,r)==adc::Err::none && r.milliC>=52000 && r.milliC<53000) {
            d.adc.xoCode=code;
            break;
        }
    }
    d.tick(1000);
    assert(d.adc.xoCalls==1 && d.adc.skinCalls==1 && d.adc.calls[0]==1 && d.adc.calls[1]==1);
    assert(d.zones.xo.anyPassiveReached() && d.raw==1 && d.state[0]==1 && d.state[1]==1);
    assert(d.level[0]==9 && d.level[1]==9 && d.gpuVote.acceptedKhz==500);
    d.tick(1999);
    assert(!d.publishedThermalState && d.root.speed==100);
    d.tick(2000);
    assert(d.publishedThermalState==1 && d.root.speed==95 && d.root.warning==5);
    puts("PASS XO-only pressure at 999/1000 ms with 95 percent CPU speed limit");
}

static sysctl_oid *control(const char *name) {
    for (auto *oid : controls) if (!strcmp(oid->name,name)) return oid;
    assert(false);
}

static void writeControl(sysctl_oid *o, int value, int result=0, int error=0) {
    const int before=*o->value;
    Request w{true,value,error};
    assert(config(o,o->value,&w)==result);
    Request r{false,-1};
    assert(!config(o,o->value,&r) && r.value==(result ? before : value));
}

static void rates() {
    auto *floor=control("interactive_floor_mode");
    auto *up=control("up_rate_limit_us"), *down=control("down_rate_limit_us");
    assert(*floor->value==1 && !*up->value && *down->value==1000);
    initRates();
    for (const auto &ds : schedState.sched)
        assert(!ds.upRateLimitAbs && ds.downRateLimitAbs==24000);
    writeControl(floor,-1,EINVAL);
    writeControl(floor,3,EINVAL);
    for (int v : {0,2,1}) writeControl(floor,v);
    for (auto *ctl : {up,down}) {
        writeControl(ctl,-1,EINVAL);
        writeControl(ctl,50001,EINVAL);
        writeControl(ctl,200,EIO,EIO);
        writeControl(ctl,200,EOPNOTSUPP);
    }
    std::mutex lock;
    schedState.fcLock[0]=&lock;
    auto consistent = [&] {
        for (const auto &ds : schedState.sched) {
            assert(ds.upRateLimitAbs==uint64_t(*up->value)*24);
            assert(ds.downRateLimitAbs==uint64_t(*down->value)*24);
        }
    };
    consistent();
    for (auto *ctl : {up,down}) for (int us : {50000,1,0,45}) {
        writeControl(ctl,us);
        consistent();
    }
    auto write = [&](int base) {
        for (int i=0;i<2000;++i) {
            auto *o=i%2 ? up : down;
            Request w{true,base+i};
            assert(config(o,o->value,&w)==0);
        }
    };
    std::thread a(write,10), b(write,30000);
    a.join(); b.join();
    consistent();
    Service dev;
    writeControl(floor,2);
    writeControl(up,750);
    writeControl(down,3500);
    dev.tick(1000);
    assert(dev.floorMode==2 && dev.upUs==750 && dev.downUs==3500);
    writeControl(floor,1);
    writeControl(up,0);
    writeControl(down,1000);
    dev.tick(2000);
    assert(dev.floorMode==1 && !dev.upUs && dev.downUs==1000);
    schedState.fcLock[0]=nullptr;
    puts("PASS rate bounds, missing lock, two-domain publication and 4000 concurrent writes");
}

static void rollback() {
    auto *ctl = control("thermal_smooth");
    assert(*ctl->value==1);
    writeControl(ctl,-1,EINVAL);
    writeControl(ctl,2,EINVAL);
    writeControl(ctl,0,EIO,EIO);
    Service d;
    d.tm[1] = {true,905};
    for (unsigned i=1; i<=6; ++i) {
        ++d.tm[1].temp;
        d.tick(i*1000);
    }
    d.tm[1].temp=750;
    d.tick(6300);
    const auto held=d.state[1];
    assert(held>=5 && !d.zones.tsens[1][1].anyPassiveReached());
    writeControl(ctl,0);
    d.tm[1].base=false;
    d.tick(9000);
    assert(d.state[1]==held);
    d.tm[1].base=true;
    for (unsigned ms=9300;ms<29000;ms+=250) {
        d.tick(ms);
        const unsigned steps=1+(ms-9300)/500;
        assert(d.state[1]==(steps<held ? held-steps : 0));
    }
    assert(!d.state[1] && !d.raw && !d.root.warning);
    d.tm[1].temp=850;
    d.tick(30000);
    // Legacy recomputes the cooling device once per sensor. Preserve
    // that control for the same four inputs used by the original service.
    assert(d.state[1]==4 && d.level[1]==6 && !d.publishedThermalState);
    d.tick(30999);
    assert(!d.publishedThermalState);
    d.tick(31000);
    assert(d.publishedThermalState==1 && d.root.speed==80);
    Service mild;
    mild.tm[1]={true,850,true};
    mild.tick(1000);
    assert(mild.state[1]==1 && !mild.publishedThermalState);
    mild.tm[1].base=false;
    mild.tick(3999);
    assert(!mild.publishedThermalState);
    mild.tick(4000);
    assert(mild.publishedThermalState==1 && mild.root.speed==95);
    mild.tm[1]={true,550,true};
    mild.tick(4200);
    assert(!mild.state[1] && !mild.raw);
    mild.tick(9199);
    assert(mild.publishedThermalState==1);
    mild.tick(9200);
    assert(!mild.publishedThermalState);
    mild.tm[1].temp=850;
    mild.tick(10000);
    writeControl(ctl,1);
    mild.tick(12999);
    assert(!mild.publishedThermalState);
    mild.tick(13000);
    assert(mild.publishedThermalState==1);
}

static void cadence() {
    using namespace envelope;
    for (bool smooth : {false,true}) for (bool reverse : {false,true}) {
        Zones z;
        z.smoothDamped = smooth;
        for (unsigned i=0; i<3; ++i) z.setMaxState(i,15);
        z.beginTick(1000);
        if (reverse) z.sample(z.xo,52500,1000);
        for (unsigned s=1; s<=4; ++s) {
            z.sample(z.tsens[1][reverse ? 5-s : s],85000,1000);
            z.sample(z.tsens[2][reverse ? 5-s : s],90500,1000);
            assert(z.cdev[kCpu1].state==(smooth ? 0u : s+unsigned(reverse)));
            assert(z.cdev[kGpu].state==(smooth ? 0u : s+(reverse ? 5u : 0u)));
        }
        if (!reverse) z.sample(z.xo,52500,1000);
        if (smooth) for (const auto &dev : z.cdev) assert(dev.state==0);
        z.endTick();
        assert(z.cdev[kCpu0].state==1 && z.cdev[kCpu1].state==(smooth ? 1u : 5u));
        assert(z.cdev[kGpu].state==(!smooth && reverse ? 9u : 5u));
    }
    Zones z;
    z.smoothDamped = true;
    z.setMaxState(kCpu1,15);
    auto sample = [&](unsigned ms, int temp, unsigned expected) {
        z.beginTick(ms);
        z.sample(z.tsens[1][1],temp,ms);
        z.endTick();
        assert(z.cdev[kCpu1].state==expected);
    };
    sample(1000,85500,1);
    sample(1500,86000,1);
    sample(2000,86500,2);
    sample(2250,88500,2);
    sample(2500,88500,3);
    sample(2750,90500,5);
    sample(3000,90000,5);
    sample(3250,83000,5);
    sample(5000,82000,4);
    sample(5250,79500,4);
    sample(5500,79500,3);
    sample(5750,55000,0);
    sample(6000,90500,2);
    sample(6300,75000,2);
    z.smoothDamped=false;
    sample(6600,74000,0);

    auto *ctl = control("thermal_smooth");
    Service d;
    d.tm[1].base = true;
    std::thread writer([&] {
        for (unsigned i=0;i<2000;++i) writeControl(ctl,i&1);
    });
    for (unsigned i=0; i<2000; ++i) {
        d.tm[1].temp = i%2 ? 550 : 855;
        d.tick(1000+300*i);
        assert(d.state[1]==(i%2 ? 0u : d.zones.smoothDamped ? 1u : 4u));
        assert(d.raw==(i%2 ? 0 : 1));
    }
    writer.join();
    puts("PASS staged poll: shared raw state, pressure dwell, emergency, rollback, snapshot and 2000 control writes");
}

int main() {
    rates();
    cycle();
    rollback();
    cadence();
    trips();
    channels();
    xoPressure();
    puts("PASS staged elden trips, both ADC command sets, 131072 codes, connector publication and critical requests");
}
