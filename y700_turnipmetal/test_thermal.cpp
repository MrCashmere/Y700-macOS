// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Host interfaces for the staged thermal service. No hardware or shutdown calls.
#include "PmicAdc.h"
#include "ErhaiThermalConnectors.h"
#include "ThermalEnvelope.h"
#include "EldenThermal.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace sm8750thermal;

using IOSimpleLock = bool;
void IOSimpleLockLock(bool *l) { assert(!*l); *l = true; }
void IOSimpleLockUnlock(bool *l) { assert(*l); *l = false; }
void IOLog(const char *,...) {}
uint64_t nowUs(void *) { return 99000; }
#include "Connector.inc"

struct Service {
    struct {
        adc::Err stopped = adc::Err::none;
        uint16_t codes[2]{0x8000,0x2000};
        unsigned calls[2]{};
        adc::Err convert(const adc::ChannelDesc &c,adc::Reading &r) {
            const auto i = &c - adc::connectors;
            assert(i==0 || i==1);
            ++calls[i];
            r.code = codes[i];
            return adc::scale(c,r);
        }
    } adc;
    adc::Err connectorErr[2]{};
    bool adcReady = true;
    unsigned removed = 0;
    void removeProperty(const char *key) { assert(!strcmp(key,"usb2-connector-mC")); ++removed; }
    void setProperty(const char *,const char *) {}
    void setProperty(const char *,uint64_t,unsigned) {}
#include "Reader.inc"

    struct Sensor {
        bool base = false;
        int temp = 0;
        uint32_t read(unsigned) { return (1u<<21) | (uint32_t(temp)&0xfff); }
    } tm[4];
    int hottestDeciC[3]{};
    struct {
        unsigned count = 2;
        struct { uint32_t khz; } levels[2]{{1000},{2000}};
    } domains[2];
    struct Timer {
        unsigned requests = 0;
        void setTimeoutMS(unsigned n) { assert(n==1000); ++requests; }
    } clock, *timer = &clock;
    envelope::Zones zones;
    bool halting = false;
    unsigned throttles[2]{}, parked = 0, requests = 0, criticalReports = 0;
    void scaleCpu(unsigned d,unsigned lo,unsigned hi,uint64_t now,bool urgent) {
        assert(d<2 && !lo && !hi && now==80 && urgent);
        ++throttles[d];
    }
    void publishThermalPressure(envelope::Stage stage, unsigned pct, int deciC) {
        assert(stage==envelope::Stage::Critical && pct==50 && deciC==1250);
        assert(throttles[0]==criticalReports+1 && throttles[1]==criticalReports+1);
        ++criticalReports;
    }
    void adreno830_dcvs_park() { ++parked; }
    unsigned shutdownCall = 9;
    void thread_call_enter(unsigned token) { assert(token==9 && parked); ++requests; }
    uint64_t mach_absolute_time() { return 80; }
    void poll(uint64_t nowMs) {
        const bool doLog = false;
#include "Critical.inc"
    }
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
        dev.poll(100);
        assert(!dev.halting && !dev.parked && !dev.requests);
        dev.tm[c].temp = 1250;
        dev.poll(200);
        dev.poll(300);
        assert(dev.halting && dev.parked==2 && dev.requests==1 &&
               dev.clock.requests==2 && dev.criticalReports==2);
    }
}

int main() {
    trips();
    channels();
    puts("PASS staged elden trips, both ADC command sets, 131072 codes, connector publication and critical requests");
}
