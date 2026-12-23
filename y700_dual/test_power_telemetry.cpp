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
int main() { protocol(); mapping(); }
