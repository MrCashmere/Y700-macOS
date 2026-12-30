// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Ordinary read-only power telemetry, sensor stream and rotation policies.
#include "PowerSourceMap.h"
#include "AutoStream.h"
#include "AutoRotate.h"
#include "Thermistor.h"
#include "ThermalNotifyMap.h"
#include <cstdio>
#include <initializer_list>
using namespace erhaipower;
using I=long long;
static void emit(int id,std::initializer_list<I> values){
  std::printf("%d",id);for(I x:values)std::printf(" %lld",x);std::putchar('\n');
}
static void set(PbmState& b,int f,int v){b.value[f]=v;b.valid|=pagani_bm_bit(f);}
static PbmState battery(){
 PbmState b{};set(b,PbmCapacity,8250);set(b,PbmFull,12000000);
 set(b,PbmDesign,12140000);set(b,PbmChargeCounter,9900000);
 set(b,PbmVoltage,4000000);set(b,PbmCurrent,-1500000);
 set(b,PbmStatus,1);set(b,PbmUsbOnline,1);set(b,PbmUsbVoltage,5000000);
 set(b,PbmUsbCurrent,1500000);set(b,PbmUsbCurrentMax,2000000);
 set(b,PbmUsbInputLimit,1500000);set(b,PbmUsbAdapter,3);
 return b;
}
static void power(){
 auto b=battery();Sm8750ChargeContract c{};ChargeView v{};
 auto p=mapPower(b,c,v,100000);
 emit(471,{p.valid,p.percent,p.fullMah,p.designMah,p.rawMah,p.voltageMv});
 // Inclusive boundaries: valid sample at minimum pack size and voltage; high size/voltage also valid.
 set(b,PbmFull,4000000);set(b,PbmDesign,4000000);set(b,PbmChargeCounter,4000000);set(b,PbmVoltage,2500000);
 auto lo=mapPower(b,c,v,100000);
 set(b,PbmFull,20000000);set(b,PbmDesign,20000000);set(b,PbmChargeCounter,20000000);set(b,PbmVoltage,5000000);
 auto hi=mapPower(b,c,v,100000);set(b,PbmVoltage,5001000);
 emit(472,{lo.valid,hi.valid,mapPower(b,c,v,100000).valid});
 b=battery();set(b,PbmChargeCounter,12600000);
 auto allowance=mapPower(b,c,v,100000);set(b,PbmChargeCounter,12601000);
 auto exceed=mapPower(b,c,v,100000);set(b,PbmChargeCounter,-2000);
 emit(473,{allowance.valid,exceed.valid,mapPower(b,c,v,100000).valid});
 b=battery();p=mapPower(b,c,v,100000);
 set(b,PbmCurrent,1250000);set(b,PbmStatus,2);auto dis=mapPower(b,c,v,100000);
 emit(474,{p.amperageMa,p.batteryPowerMw,p.charging,dis.amperageMa,dis.batteryPowerMw,dis.charging});
 b=battery();v.modelKnown=true;v.online=false;p=mapPower(b,c,v,100000);
 set(b,PbmUsbOnline,0);v.online=true;auto held=mapPower(b,c,v,100000);
 emit(475,{p.online,p.charging,p.watts,p.adapterKind==AdapterKind::None,held.online,held.charging});
 b=battery();v={};set(b,PbmStatus,4);p=mapPower(b,c,v,100000);
 v.supervised=true;v.full=false;auto sup=mapPower(b,c,v,100000);
 v.full=true;auto full=mapPower(b,c,v,100000);
 emit(476,{p.full,p.charging,sup.full,sup.charging,full.full,full.charging});
 b=battery();v={};v.limitHeld=true;p=mapPower(b,c,v,100000);
 I reason=I(notChargingReason(p,v));ChargeView offView;offView.limitHeld=true;set(b,PbmUsbOnline,0);auto off=mapPower(b,c,v,100000);
 v.limitHeld=false;v.holding=true;set(b,PbmUsbOnline,1);auto held2=mapPower(b,c,v,100000);
 emit(477,{p.charging,reason,I(notChargingReason(off,offView)),held2.charging,I(notChargingReason(held2,v))});
 b=battery();v={};c.valid=1;c.updated_ms=100000;c.mv=9000;c.ma=2500;
 auto fresh=mapPower(b,c,v,115000);auto stale=mapPower(b,c,v,115001);auto earlier=mapPower(b,c,v,99999);
 emit(478,{fresh.contractKnown,fresh.mv,fresh.ma,stale.contractKnown,stale.mv,stale.ma,earlier.contractKnown});
 c.pdos=2;c.object=2;c.source_pdo[0]=(100U<<10)|200U;c.source_pdo[1]=(180U<<10)|250U;
 auto previous=mapPower(b,c,v,100001);c.notify_pending=1;p=mapPower(b,c,v,100001);
 emit(479,{previous.contractKnown,previous.hvcCount,previous.hvcIndex,p.contractKnown,p.mv,p.ma,p.adapterKind==AdapterKind::UsbCdp,p.hvcCount});
 c={};set(b,PbmUsbType,8);set(b,PbmUsbAdapter,2);p=mapPower(b,c,v,100000);
 set(b,PbmUsbAdapter,0);auto fallback=mapPower(b,c,v,100000);
 emit(480,{I(p.adapterKind),I(fallback.adapterKind)});
 set(b,PbmUsbAdapter,8);set(b,PbmUsbRealType,0x81);p=mapPower(b,c,v,100000);
 emit(481,{I(p.adapterKind),p.description&&p.description[0]=='Q'});
 v.path=PathPump;p=mapPower(b,c,v,100000);v.path=PathPps;auto pps=mapPower(b,c,v,100000);
 v.path=PathFixed9;auto fixed=mapPower(b,c,v,100000);
 v.path=PathQc9;auto qc=mapPower(b,c,v,100000);
 v.path=PathBase;v.svooc=true;auto hint=mapPower(b,c,v,100000);
 emit(482,{I(p.adapterKind),I(pps.adapterKind),I(fixed.adapterKind),I(qc.adapterKind),I(hint.adapterKind)});
 b=battery();v={};c.status_valid=1;c.updated_ms=100000;c.connected=1;c.sink=1;c.pd=1;
 p=mapPower(b,c,v,100001);c.sink=0;auto source=mapPower(b,c,v,100001);
 emit(483,{p.contractKnown,I(p.adapterKind),I(source.adapterKind)});
 c={};v.pump=true;v.pumpMv=10000;v.pumpMa=2300;v.pumpW=80;p=mapPower(b,c,v,100000);
 v.pumpW=0;auto actual=mapPower(b,c,v,100000);
 emit(484,{p.watts,p.mv,p.ma,p.systemVoltageInMv,p.systemCurrentInMa,I(p.systemPowerInMw),actual.watts});
 v={};v.raised=true;v.mv=9000;v.ma=2000;p=mapPower(b,c,v,100000);
 emit(485,{p.watts,p.mv,p.ma,p.systemVoltageInMv,p.systemCurrentInMa,I(p.systemPowerInMw)});
 v={};set(b,PbmUsbCurrentMax,0);p=mapPower(b,c,v,100000);
 set(b,PbmUsbInputLimit,0);auto defaults=mapPower(b,c,v,100000);
 set(b,PbmUsbVoltage,3000000);auto under=mapPower(b,c,v,100000);
 emit(486,{p.ma,defaults.ma,under.mv,under.systemVoltageInMv});
 b=battery();b.valid&=~pagani_bm_bit(PbmUsbCurrent);p=mapPower(b,c,v,100000);
 set(b,PbmUsbCurrent,0);auto zero=mapPower(b,c,v,100000);
 set(b,PbmUsbCurrent,-1000000);auto reverse=mapPower(b,c,v,100000);
 emit(487,{p.systemCurrentInMa,I(p.systemPowerInMw),zero.systemCurrentInMa,reverse.systemCurrentInMa,p.ma});
 b=battery();set(b,PbmVoltage,4001000);set(b,PbmCurrent,-1500000);set(b,PbmUsbVoltage,5001000);set(b,PbmUsbCurrent,1500000);
 p=mapPower(b,c,v,100000);set(b,PbmUsbCurrent,100000);auto clamp=mapPower(b,c,v,100000);
 set(b,PbmCurrent,1500000);auto drain=mapPower(b,c,v,100000);
 emit(488,{p.batteryPowerMw,I(p.systemPowerInMw),I(p.systemLoadMw),I(clamp.systemLoadMw),drain.batteryPowerMw,I(drain.systemLoadMw)});
 b=battery();set(b,PbmTimeToEmpty,7200);set(b,PbmTimeToFull,3600);
 p=mapPower(b,c,v,100000);set(b,PbmCurrent,1500000);set(b,PbmStatus,2);auto empty=mapPower(b,c,v,100000);
 set(b,PbmCurrent,0);auto idle=mapPower(b,c,v,100000);
 emit(489,{p.toEmpty,p.toFull,empty.toEmpty,empty.toFull,idle.toEmpty,idle.toFull});
 b=battery();set(b,PbmCycles,-1);p=mapPower(b,c,v,100000);set(b,PbmCycles,0);auto zeroCycles=mapPower(b,c,v,100000);
 b.valid&=~pagani_bm_bit(PbmCycles);auto missing=mapPower(b,c,v,100000);
 emit(490,{p.hasCycleCount,p.cycleCount,zeroCycles.hasCycleCount,zeroCycles.cycleCount,missing.hasCycleCount});
}
static PasStream stream(PasConfig c={2000,3000,2,1000,32000}) {PasStream s;pas_init(&s,&c);return s;}
static int send(PasStream& s,uint64_t t){int a=pas_action(&s,t);if(a)pas_sent(&s,a,t);return a;}
static void on(PasStream& s,uint64_t t){pas_want(&s,1,t);send(s,t);pas_response(&s,1,t+10);}
static void sensors(){
 auto s=stream({700,800,1,300,1000});on(s,100);
 pas_tick(&s,909);int before=pas_action(&s,909);pas_tick(&s,910);int disable=send(s,910);
 pas_response(&s,1,930);int enable=send(s,930);pas_response(&s,1,940);
 pas_tick(&s,1740);emit(491,{before,disable,enable,s.rearmed,s.silent,s.sessions,pas_action(&s,1740)});
 s=stream();on(s,100);pas_tick(&s,3110);
 pas_want(&s,0,3111);int old=s.rearm;pas_want(&s,1,3112);
 emit(492,{old,s.rearms_left,pas_action(&s,3112),pas_event(&s,3112),s.sessions});
 s=stream();on(s,100);int first=pas_event(&s,3110);pas_tick(&s,3110);
 emit(493,{first,s.rearmed,s.rearm,pas_action(&s,3110)});
 s=stream();pas_want(&s,1,100);
 // caller withholds send acknowledgment; deadline is a due action, not a transport timeout.
 int planned=pas_action(&s,100);pas_tick(&s,8000);
 emit(494,{planned,s.outstanding,s.sessions,s.timeouts,pas_action(&s,8000),I(pas_deadline(&s,8000))});
 s=stream();on(s,100);pas_event(&s,120);pas_want(&s,0,130);send(s,130);pas_tick(&s,2130);
 int dirty=s.dirty;int beforeRetry=pas_action(&s,3129);int retry=send(s,3130);pas_response(&s,1,3140);
 emit(495,{dirty,beforeRetry,retry,s.state,s.dirty,pas_action(&s,3141),s.timeouts});
 s=stream();on(s,100);pas_want(&s,0,200);send(s,200);pas_response(&s,0,210);
 int off=pas_action(&s,220);I wait=s.retry_at;pas_want(&s,1,230);
 emit(496,{off,wait,I(s.retry_at),s.fails,pas_action(&s,230)});
 s=stream();on(s,100);pas_want(&s,0,200);send(s,200);pas_error(&s,201);
 int dirtyBefore=s.dirty;int dropped=pas_event(&s,202);pas_response(&s,1,210);
 emit(497,{dirtyBefore,dropped,s.dirty,s.errors,s.fails,s.state,pas_action(&s,211)});
 s=stream({700,800,1,300,1000});pas_want(&s,1,100);uint64_t t=100;I delays[4];
 for(unsigned i=0;i<4;i++){send(s,t);pas_response(&s,0,t);delays[i]=s.retry_at-t;t=s.retry_at;}
 emit(498,{delays[0],delays[1],delays[2],delays[3],s.errors});
 s=stream();auto other=stream();pas_want(&s,1,100);send(s,100);on(other,100);pas_event(&other,150);
 pas_tick(&s,2100);pas_tick(&other,2100);
 emit(499,{s.timeouts,s.dirty,other.state,other.timeouts,pas_event(&other,2200),other.sessions});
 s=stream({700,800,1,300,1000});t=4294967000ULL;pas_want(&s,1,t);send(s,t);pas_tick(&s,t+699);
 int outstanding=s.outstanding;pas_tick(&s,t+700);
 emit(500,{outstanding,s.timeouts,s.dirty,I(pas_deadline(&s,t+700)),pas_action(&s,t+999),pas_action(&s,t+1000)});
}
static ParAgent rot(){
 ParConfig c;par_defaults(&c);ParAgent a;par_init(&a,&c);par_observed(&a,0,100);
 par_cover(&a,PAR_COVER_DETACHED,100);par_touch_done(&a,0,1,100);par_edge(&a,PS_EDGE_TOP,100);
 par_step(&a,100,1);return a;
}
static void rotations(){
 auto a=rot();par_edge(&a,PS_EDGE_LEFT,2000);par_step(&a,2000,1);int want=par_step(&a,2600,1).apply;par_applied(&a,90,1,2600);
 par_observed(&a,45,2650);par_observed(&a,180,2700);int pending=a.asked,shown=a.shown,change=a.manual_changes;
 par_observed(&a,90,2800);
 emit(501,{want,pending,shown,change,a.shown,a.confirmed,par_step(&a,2800,1).touch});
 a=rot();par_edge(&a,PS_EDGE_LEFT,2000);par_step(&a,2000,1);par_step(&a,2600,1);par_applied(&a,90,1,2600);
 par_edge(&a,PS_EDGE_RIGHT,2800);int waiting=par_step(&a,2800,1).apply;
 par_observed(&a,90,3000);par_touch_done(&a,90,1,3000);
 int first=par_step(&a,3000,1).apply;int second=par_step(&a,3599,1).apply;
 emit(502,{waiting,first,second,par_step(&a,3600,1).apply});
 a=rot();par_observed(&a,90,2000);int firstTouch=par_step(&a,2000,1).touch;par_touch_done(&a,90,0,2000);
 par_observed(&a,180,2500);int holdTouch=par_step(&a,2500,1).touch;
 emit(503,{firstTouch,holdTouch,I(par_deadline(&a,2500)),par_step(&a,7000,1).touch,a.touch});
 a=rot();par_edge(&a,PS_EDGE_LEFT,2000);par_step(&a,2000,1);par_observed(&a,180,2200);
 par_edge(&a,PS_EDGE_NONE,2300);par_step(&a,2300,1);int manual=a.manual;par_edge(&a,PS_EDGE_LEFT,3000);
 emit(504,{manual,a.manual,par_step(&a,3000,1).apply,par_step(&a,4100,1).apply});
 a=rot();par_lock(&a,1);par_observed(&a,180,2000);par_cover(&a,PAR_COVER_ATTACHED,3000);
 emit(505,{a.locked,a.shown,par_step(&a,3000,1).apply,par_step(&a,3000,1).touch});
 a=rot();par_edge(&a,PS_EDGE_LEFT,2000);par_step(&a,2000,0);
 auto d=par_step(&a,2600,0);I changed=a.rot.changed_ms;int stored=a.rot.rotation;
 par_edge(&a,PS_EDGE_RIGHT,2700);par_step(&a,2700,0);
 emit(506,{d.want,d.apply,changed,stored,par_step(&a,3300,1).apply});
 a=rot();par_edge(&a,PS_EDGE_LEFT,2000);par_step(&a,2000,1);par_step(&a,2600,1);par_applied(&a,90,1,2600);
 par_observed(&a,90,2700);par_touch_done(&a,90,1,2700);par_observed(&a,90,3000);
 emit(507,{a.confirmed,a.manual_changes,a.asked,par_step(&a,3000,1).touch,I(par_deadline(&a,3000))});
}
static void thermal(){
 using namespace sm8750thermal::ntc;
 // Exact rational examples with synthetic full scales/pullup values, including >32-bit intermediate.
 emit(508,{I(ohmsOf(120,480,100000)),I(ohmsOf(60000,65535,200000)),I(ohmsOf(65534,65535,100000))});
 // Arbitrary resistance readings, not ADC register manipulation or physical calibration.
 emit(509,{milliC(100000),milliC(102424),milliC(97701),milliC(5000000),milliC(1)});
 I nominal=I(erhai_thermal_pressure_from_state(0)),moderate=I(erhai_thermal_pressure_from_state(1));
 auto invalid=erhai_thermal_pressure_from_state(-1);
 I serious=I(erhai_thermal_pressure_from_state(2)),critical=I(erhai_thermal_pressure_from_state(3));
 emit(510,{nominal,moderate,serious,critical,erhai_thermal_pressure_should_post(1,invalid),
   erhai_thermal_pressure_should_post(1,1),erhai_thermal_pressure_should_post(1,3),erhai_thermal_pressure_should_post(3,0)});
}
int main(){power();sensors();rotations();thermal();}
