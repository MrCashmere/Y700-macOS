// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Use the actual staged mapper and IOPM owner with the upstream host IOKit fixture.
#include <PowerSource.cpp>
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace erhaipower;

static void put(PbmState &b,int field,int value) {
    b.valid|=pagani_bm_bit(field);
    b.value[field]=value;
}
static void cycle(PbmState &b,int problem,unsigned reads,bool timeout=false) {
    const unsigned expected[]={0,1,3,4};
    uint8_t tx[24],rx[25]{};
    unsigned n=0,total=0,start=b.cycles_done;
    pagani_bm_refresh(&b,1);
    while(b.cycles_done==start) {
        assert(++total<=PbmFields && pagani_bm_next(&b,tx)==24);
        assert(!pagani_bm_next(&b,tx));
        unsigned op=pbat_le32(tx+8),id=pbat_le32(tx+16);
        assert(!pbat_le32(tx+12) && !pbat_le32(tx+20));
        assert(op==PBM_OP_USB_GET || op==PBM_OP_BATTERY_GET || op==0x34);
        assert(op!=PBM_OP_BATTERY_GET || id<=21);
        assert(op!=PBM_OP_USB_GET || id<=7);
        int value=id==12?3200:id==13?2:1;
        if(op==0x34) {
            assert(n<4 && id==expected[n++]);
            value=id==0?1:id==1?9000000:id==3?900000:2500000;
            if(problem==-2 && !id) value=0;
        }
        memcpy(rx,tx,24);
        pbat_put32(rx+12,id);
        pbat_put32(rx+16,uint32_t(value));
        if(op==0x34) {
            const auto ignored=b.ignored;
            pbat_put32(rx+8,PBM_OP_USB_GET);
            assert(erhai_battery_receive(&b,rx,24)==PbmIgnored);
            pbat_put32(rx+8,0x34);
            pbat_put32(rx+4,PBM_TYPE_NOTIFY);
            assert(erhai_battery_receive(&b,rx,24)==PbmIgnored);
            pbat_put32(rx+4,PBM_TYPE_REQUEST);
            pbat_put32(rx+12,id+1);
            assert(erhai_battery_receive(&b,rx,24)==PbmIgnored);
            pbat_put32(rx+12,id);
            assert(erhai_battery_receive(&b,rx,23)==PbmIgnored);
            assert(erhai_battery_receive(&b,rx,25)==PbmIgnored);
            assert(b.ignored==ignored+5 && b.in_flight);
            if(problem==int(id)) {
                if(timeout) {
                    pagani_bm_timeout(&b);
                    assert(erhai_battery_receive(&b,rx,24)==PbmIgnored);
                    break;
                }
                pbat_put32(rx+20,1);
            }
        }
        int result=erhai_battery_receive(&b,rx,24);
        assert(result==PbmAnswer || result==PbmCycleDone);
    }
    assert(b.cycles_done==start+1 && !pagani_bm_busy(&b) && n==reads);
}

static void protocol() {
    PbmState b;
    erhai_battery_init(&b);
    assert(b.layout==PbmLayoutUnknown);
    cycle(b,-1,4);
    assert(b.layout==PbmLayoutOplus && pagani_bm_has(&b,PbmWlsCurrentMax));
    for(unsigned op=0x30;op<0x36;++op) for(unsigned i=0;i<128;++i)
        assert(pagani_bm_set(&b,op,i,42,0)==-2);
    assert(!b.sets_sent && !b.queued);
    cycle(b,-2,1);
    assert(!pagani_bm_has(&b,PbmWlsVoltage) && !pagani_bm_has(&b,PbmWlsCurrentMax));
    for(bool timed:{true,false}) {
        unsigned n=0;
        for(int id:{0,1,3,4}) {
            cycle(b,-1,4);
            cycle(b,id,++n,timed);
            for(int i=PbmWlsOnline+int(n)-1;i<=PbmWlsCurrentMax;++i) assert(!pagani_bm_has(&b,i));
            assert(pagani_bm_has(&b,PbmVoltage));
        }
    }
    assert(b.errors==4 && b.timeouts==4 && b.sets_sent==0);
    puts("PASS PBM probes, read-only fields, 0x34 frame validation, bounded timeouts and late replies");
}

static void mapping() {
    PbmState b{};
    put(b,PbmCapacity,6800); put(b,PbmPresent,1); put(b,PbmStatus,1);
    put(b,PbmVoltage,4000000); put(b,PbmTemperature,3200); put(b,PbmCurrent,-1000000);
    put(b,PbmChargeCounter,5200000); put(b,PbmFull,7600000); put(b,PbmDesign,7600000);
    put(b,PbmWlsVoltage,9000000); put(b,PbmWlsCurrent,900000); put(b,PbmWlsCurrentMax,2500000);
    put(b,PbmUsbAdapter,8);
    ChargeView v;
    v.modelKnown=v.online=v.supervised=v.pump=true;
    Sm8750ChargeContract c{};
    auto map=[&](){return mapPower(b,c,v,50000);};
    assert(!map().online && !map().charging);
    put(b,PbmWlsOnline,1);
    auto p=map();
    assert(p.valid && p.online && p.charging && p.batteryPowerMw==4000 && p.systemPowerInMw==8100);
    assert(p.mv==9000 && p.ma==2500 && p.systemLoadMw==4100 && p.adapterKind==AdapterKind::TypeC);
    put(b,PbmCurrent,1000000);
    p=map();
    assert(!p.charging && p.batteryPowerMw==-4000 && p.systemLoadMw==12100);
    put(b,PbmCurrent,0); assert(!map().charging);
    put(b,PbmCurrent,-1000000);
    c.linked=c.status_valid=c.valid=c.connected=c.pd=c.sink=c.object=c.pdos=1;
    c.connector=2; c.updated_ms=49999;
    c.mv=9000; c.ma=2000; c.protocol=SM8750_CONTRACT_FIXED;
    c.source_pdo[0]=(180u<<10)|300;
    c.rdo=(1u<<28)|(200u<<10)|200;
    p=map();
    assert(p.contractKnown && p.adapterKind==AdapterKind::UsbPd && p.watts==18 && p.hvcCount==1);
    assert(p.systemPowerInMw==8100);
    c.protocol=SM8750_CONTRACT_PPS;
    c.source_pdo[0]=(0xcu<<28)|(110u<<17)|(33u<<8)|60u;
    c.rdo=(1u<<28)|(450u<<9)|40u;
    p=map();
    assert(p.contractKnown && p.adapterKind==AdapterKind::UsbPdPps && p.systemPowerInMw==8100);
    c.rdo=0;
    assert(!map().contractKnown && !map().hvcCount);
    c.rdo=(1u<<28)|(450u<<9)|40u;
    c.connector=1; assert(!map().contractKnown);
    c.connector=2; c.updated_ms=1000;
    assert(!map().contractKnown && !map().hvcCount && map().adapterKind==AdapterKind::TypeC);
    c.updated_ms=50000; c.notify_pending=1; assert(!map().contractKnown);
    c.notify_pending=0; c.sink=0; assert(!map().online);
    c.sink=1; put(b,PbmWlsVoltage,5000000); assert(!map().contractKnown);
    put(b,PbmWlsVoltage,9000000); put(b,PbmWlsOnline,2); assert(!map().online);
    put(b,PbmWlsOnline,1); b.valid&=~pagani_bm_bit(PbmWlsVoltage); assert(!map().online);
    put(b,PbmWlsVoltage,9000000); put(b,PbmWlsCurrent,-1000000);
    assert(!map().systemPowerInMw);
    put(b,PbmWlsCurrent,900000);
    put(b,PbmUsbOnline,1); put(b,PbmUsbVoltage,5100000); put(b,PbmUsbCurrent,1900000);
    put(b,PbmWlsVoltage,9000000);
    assert(map().online && map().systemPowerInMw==9690 && !map().contractKnown);
    b.valid&=~pagani_bm_bit(PbmUsbOnline);
    IOService owner;
    assert(publish(&owner,b,c,v,50000) && published->isCharging());
    auto flag=[](const char *s){return dynamic_cast<const OSBoolean *>(published->psProperty(s))->getValue();};
    assert(flag("AppleRawExternalConnected") && flag("AdapterContractKnown"));
    b.valid&=~pagani_bm_bit(PbmCurrent);
    assert(!publish(&owner,b,c,v,50000) && !published->isCharging());
    assert(!flag("AppleRawExternalConnected") && !flag("AdapterContractKnown") && !flag("TelemetryValid"));
    published->free(); published->release(); published=nullptr;
    puts("PASS short-edge input, signed battery power, dual input, matching PD and stale adapter reset");
}
#ifdef Y700_DIRECT_TELEMETRY
// Fixtures from chenyuhao0628/legion-y700-gen4-macos 0c58a09, experiment 89.
static void directCharge() {
    PbmState b{};
    IOService owner;
    Sm8750ChargeContract c{};
    ChargeView view{};
    put(b,PbmCapacity,4400); put(b,PbmPresent,1); put(b,PbmStatus,1);
    put(b,PbmVoltage,4166000); put(b,PbmTemperature,3200); put(b,PbmCurrent,-11898000);
    put(b,PbmChargeCounter,3116000); put(b,PbmFull,7083000); put(b,PbmDesign,7600000);
    put(b,PbmWlsOnline,1); put(b,PbmWlsVoltage,9112000); put(b,PbmWlsCurrent,3000);
    put(b,PbmWlsCurrentMax,200000);
    auto check=[&](uint64_t measured, uint64_t estimated, unsigned port) {
        assert(publish(&owner,b,c,view,10000));
        const auto *t=dynamic_cast<const OSDictionary *>(published->psProperty("PowerTelemetryData"));
        assert(t);
        auto number=[&](const char *key) { return dynamic_cast<const OSNumber *>(t->getObject(key)); };
        assert(number("SystemPowerIn") && number("SystemPowerIn")->value()==measured);
        auto *input=dynamic_cast<const OSNumber *>(published->psProperty("Y700InputPort"));
        assert(input && input->value()==port);
        auto *n=number("Y700EstimatedInputMw");
        if (estimated) assert(n && n->value()==estimated);
        else assert(!n);
    };
    check(27,49594,2);
    auto p=mapPower(b,c,view,10000);
    assert(p.ma==200 && p.systemCurrentInMa==3 && !p.contractKnown);
    put(b,PbmWlsOnline,0); put(b,PbmUsbOnline,1); put(b,PbmUsbVoltage,9679000);
    put(b,PbmUsbCurrent,12000); put(b,PbmVoltage,4212000); put(b,PbmCurrent,-12036000);
    check(116,50812,1);
    put(b,PbmWlsOnline,1); put(b,PbmWlsVoltage,9100000); put(b,PbmUsbVoltage,5910000);
    put(b,PbmVoltage,4150000); put(b,PbmCurrent,-11000000);
    check(27,45677,2);
    // An inactive charging path cannot displace the stronger measured
    // port, even if the last gauge status still says "charging".
    put(b,PbmCapacity,9949); check(27,45677,2);
    put(b,PbmCapacity,9950); check(71,0,1);
    put(b,PbmCapacity,10000); check(71,0,1);
    put(b,PbmCapacity,4400);
    view.limitHeld=true; check(71,0,1);
    view.limitHeld=false; view.enabled=false; check(71,0,1);
    view.enabled=true; check(27,45677,2);
    c.linked=c.status_valid=c.connected=1; c.connector=2; c.updated_ms=10000;
    check(71,0,1);  // not a sink
    // A UCSI notification can merely announce command completion. It
    // suspends PD authorization, but cannot turn an OTG output into input.
    uint8_t bell[24]{};
    sm8750_contract_put32(bell,SM8750_CONTRACT_OWNER);
    sm8750_contract_put32(bell+8,SM8750_CONTRACT_NOTIFY);
    c.initialized=1;
    assert(sm8750_contract_receive(&c,10000,bell,sizeof bell)==1 && c.notify_pending);
    check(71,0,1);
    assert(c.notify_pending && c.updated_ms==10000 && !c.valid);
    for (unsigned port : {1u,2u}) {
        c.connector=port;
        put(b,PbmUsbOnline,port==1); put(b,PbmWlsOnline,port==2);
        put(b,PbmUsbVoltage,9100000);
        auto sample=[&](uint64_t now) { return mapPower(b,c,view,now); };
        auto cutoff=c.updated_ms+SM8750_CONTRACT_FRESH_MS;
        assert(!sample(cutoff).online && !y700EstimatedInput(sample(cutoff)));
        assert(sample(cutoff+1).online && sample(c.updated_ms-1).online);
        c.sink=1;
        assert(sample(10000).online && !sample(10000).contractKnown);
        c.sink=0;
    }
    puts("PASS pending UCSI notifications, OTG exclusion on both ports and original snapshot expiry");
    c={}; put(b,PbmUsbOnline,0);
    for (int present : {0,2,-1}) {
        put(b,PbmPresent,present);
        check(27,0,2);
        assert(!published->isCharging());
    }
    put(b,PbmPresent,1); check(27,45677,2);
    put(b,PbmStatus,4); check(27,0,2);
    put(b,PbmStatus,1); put(b,PbmCurrent,1000000); check(27,0,2);
    put(b,PbmCurrent,-11000000); put(b,PbmWlsVoltage,7499000); check(22,0,2);
    put(b,PbmWlsVoltage,9100000); b.valid&=~pagani_bm_bit(PbmWlsCurrent); check(0,0,2);
    put(b,PbmWlsCurrent,3000); check(27,45677,2);
    b.valid&=~pagani_bm_bit(PbmCurrent);
    assert(!publish(&owner,b,c,view,10001));
    auto *t=dynamic_cast<const OSDictionary *>(published->psProperty("PowerTelemetryData"));
    assert(t && !t->getObject("Y700EstimatedInputMw"));
    published->free(); published->release(); published=nullptr;

    // Low SOC on a weak adapter must still trigger the original reserve policy.
    Reserve state{};
    p.percent=2; p.charging=false; p.amperageMa=-800;
    assert(!reserve(state,p,1).critical);
    auto r=reserve(state,p,1+kDrainSettleMs);
    assert(r.critical && r.warn && !r.external);
    puts("PASS direct-charge estimate, unchanged IBUS/rating, stale data and critical reserve");
}
#endif

// Based on the announce-rate cases in upstream 8e6a69cf and e8425f3. Exercise the staged Y700 mapper.
static void announcements() {
    PbmState b{};
    IOService owner;
    Sm8750ChargeContract contract{};
    ChargeView view{};
    put(b,PbmCapacity,6800); put(b,PbmPresent,1); put(b,PbmStatus,1);
    put(b,PbmVoltage,4000000); put(b,PbmTemperature,3200); put(b,PbmCurrent,-1000000);
    put(b,PbmChargeCounter,5200000); put(b,PbmFull,7600000); put(b,PbmDesign,7600000);
    put(b,PbmUsbOnline,1); put(b,PbmUsbVoltage,5000000); put(b,PbmUsbCurrent,397000);
    put(b,PbmUsbCurrentMax,500000); put(b,PbmWlsOnline,0);
    auto sample=[&](uint64_t now,unsigned updates) {
        const unsigned count=published ? published->statusUpdates : 0;
        assert(publish(&owner,b,contract,view,now));
        assert(published->statusUpdates==count+updates);
        auto *data=dynamic_cast<const OSDictionary *>(published->psProperty("BatteryData"));
        auto read=[&](const char *name){return dynamic_cast<const OSNumber *>(data->getObject(name))->value();};
        assert(data && read("Voltage")==uint64_t(b.value[PbmVoltage]/1000));
        assert(read("StateOfCharge")==uint64_t(b.value[PbmCapacity]+50)/100);
        assert(read("Temperature")==uint64_t(b.value[PbmTemperature]));
        assert(int64_t(read("InstantAmperage"))==-int64_t(b.value[PbmCurrent])/1000);
    };
    sample(0,1);
    for (uint64_t ms=25;ms<=2000;ms+=25) {
        put(b,PbmUsbVoltage,ms%50?4971000:4260000);
        put(b,PbmUsbCurrent,ms%50?397000:0);
        put(b,PbmVoltage,ms%50?3990000:4000000);
        put(b,PbmTemperature,ms%50?3190:3210);
        put(b,PbmCurrent,ms%50?-1500000:-1000000);
        sample(ms,ms%1000==0);
    }
    sample(2999,0);
    sample(3000,1);
    view.limitHeld=true; sample(3001,1);
    assert(!published->isCharging());
    view.limitHeld=false; sample(3002,1);
    assert(published->isCharging());
    // Both input edges count, even when the stronger adapter and displayed percentage do not change.
    put(b,PbmWlsVoltage,5000000); put(b,PbmWlsCurrent,10000);
    put(b,PbmUsbCurrent,400000); put(b,PbmWlsOnline,1); sample(3003,1);
    put(b,PbmWlsOnline,0); sample(3004,1);
    put(b,PbmUsbOnline,0); put(b,PbmWlsOnline,1); sample(3005,1);
    put(b,PbmWlsOnline,0); sample(3006,1);
    put(b,PbmCapacity,6700); sample(3007,1);
    put(b,PbmPresent,0); sample(3008,1);
    put(b,PbmPresent,1); sample(3009,1);
    auto flag=[](const char *key) {
        auto *value=dynamic_cast<const OSBoolean *>(published->psProperty(key));
        assert(value);
        return value->getValue();
    };
    unsigned before=published->statusUpdates;
    invalidate();
    assert(published->statusUpdates==before+1 && !flag("TelemetryValid"));
    sample(3010,1);
    assert(flag("TelemetryValid"));
    sample(10,1); // uptime moved backwards
    sample(11,0);

    // At the same SOC, changes in the gauge alone can end and resume charging.
    put(b,PbmUsbOnline,1); sample(12,1);
    assert(published->external && published->isCharging());
    put(b,PbmStatus,2); put(b,PbmCurrent,1500000); sample(13,1);
    assert(published->external && !published->isCharging());
    put(b,PbmStatus,1); sample(14,0);
    assert(!published->isCharging());
    put(b,PbmCurrent,-1000000); sample(15,1);
    assert(published->external && published->isCharging());
    put(b,PbmStatus,2); sample(16,1);
    assert(published->external && !published->isCharging());
    put(b,PbmUsbOnline,0); sample(17,1);
    assert(!published->external && !published->isCharging());
    put(b,PbmUsbOnline,1); sample(18,1);
    assert(published->external && !published->isCharging());
    put(b,PbmUsbOnline,0); sample(19,1);

    put(b,PbmStatus,2); put(b,PbmCurrent,1500000);
    put(b,PbmUsbOnline,1); put(b,PbmCapacity,1000); put(b,PbmChargeCounter,760000);
    sample(10000,1);
    sample(39999,1);
    assert(published->external && !published->warn && !published->critical);
    sample(40000,1); // reserve settles at unchanged SOC
    assert(!published->external && published->warn && !published->critical);
    put(b,PbmCapacity,200); put(b,PbmChargeCounter,152000);
    const auto emergencies=getPMRootDomain()->emergencies;
    sample(40001,1);
    assert(getPMRootDomain()->emergencies==emergencies+1);
    sample(40002,0);
    assert(getPMRootDomain()->emergencies==emergencies+2);
    put(b,PbmCurrent,0); sample(40003,1); // only critical clears
    put(b,PbmUsbOnline,0); sample(40004,1);
    assert(getPMRootDomain()->emergencies==emergencies+3 && getPMRootDomain()->lastNotice==kIOPMPowerEmergency);

    // Upstream e8425f3: cross 3% to 2% offline, then start a fresh weak-source
    // window at 2%. The earlier 10% crossing must not satisfy this deadline.
    put(b,PbmCurrent,1500000); put(b,PbmCapacity,300); put(b,PbmChargeCounter,228000);
    sample(41000,1);
    assert(!flag("AppleRawExternalConnected") && !published->external && published->warn && !published->critical);
    const auto low=getPMRootDomain()->emergencies;
    put(b,PbmCapacity,200); put(b,PbmChargeCounter,152000);
    sample(41100,1);
    assert(!published->external && published->warn && published->critical);
    assert(getPMRootDomain()->emergencies==low+1);
    put(b,PbmUsbOnline,1);
    sample(42000,1);
    sample(42000+kDrainSettleMs-1,1);
    assert(flag("AppleRawExternalConnected") && published->external && !published->warn && !published->critical);
    assert(getPMRootDomain()->emergencies==low+1);
    sample(42000+kDrainSettleMs,1);
    assert(flag("AppleRawExternalConnected") && !published->external && published->warn && published->critical);
    assert(getPMRootDomain()->emergencies==low+2 && getPMRootDomain()->lastNotice==kIOPMPowerEmergency);
    sample(42000+kDrainSettleMs+1,0);
    assert(getPMRootDomain()->emergencies==low+3);
    put(b,PbmCurrent,0); sample(42000+kDrainSettleMs+100,1);
    assert(flag("AppleRawExternalConnected") && !published->external && published->warn && !published->critical);
    assert(getPMRootDomain()->emergencies==low+3);
    puts("PASS offline 3% to 2%, independent weak 2% crossing and latched reserve");
#ifdef Y700_DIRECT_TELEMETRY
    // No time before a wake counts towards the new weak-supply window.
    put(b,PbmCurrent,1500000);
    const uint64_t start=100000;
    view.afterWake=true;
    sample(start,1);
    assert(published->external && !published->critical && !published->warn);
    view.afterWake=false;
    sample(start+kDrainSettleMs-1,1);
    assert(published->external && !published->critical);
    view.afterWake=true;
    sample(start+kDrainSettleMs,0);
    view.afterWake=false;
    sample(start+2*kDrainSettleMs-1,1);
    assert(!published->critical && getPMRootDomain()->emergencies==low+3);
    sample(start+2*kDrainSettleMs,1);
    assert(published->critical && getPMRootDomain()->emergencies==low+4);
    invalidate();
    sample(start+2*kDrainSettleMs+1,1);
    assert(published->external && !published->critical);
    put(b,PbmUsbOnline,0);
    view.afterWake=true;
    sample(start+2*kDrainSettleMs+2,1);
    assert(published->critical && !published->external && getPMRootDomain()->emergencies==low+5);
    puts("PASS reserve reset after wake, stale telemetry and immediate offline emergency");
#endif
    published->free(); published->release(); published=nullptr;
    puts("PASS 40 Hz battery burst, fresh readings, immediate dual input, charging, stale recovery and emergency");
}

int main() {
    announcements();
    protocol();
    mapping();
#ifdef Y700_DIRECT_TELEMETRY
    directCharge();
#endif
}
