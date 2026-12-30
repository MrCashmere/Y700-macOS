// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Ordinary synthetic scan events, queues and monotonic clock. No real radio,
// network interface, saved profile, user environment or Darwin object.
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "WifiProfile.h"
#include "Sm8750WifiNet.h"
#include "WifiNameScan.h"
using namespace sm8750wifi;
struct IOService;
struct ScanLink { WmiScanRequest request; ScanList scan; struct { uint32_t vdevId=0; } options; } gLink;
struct Station { bool vdevUp=false; uint32_t disconnect=0; uint8_t bssid[6]={}; bool scanAsked=false,scanDone=false; uint32_t scanId=0; } gSta;
struct { uint32_t bgScanS=120,scanWaitMs=100,bssid=0; } gArgs;
struct ControlBoundary {
  bool stopped=false,permitted=true;
  bool radioStop()const{return stopped;}
  bool read()const{return permitted;}
  bool allowed(bool value)const{return value;}
} gUserControl;
static uint8_t gL8Out[kStaOutBytes+64];
static ScanEntry storage[8];
static NameScan gNameScan;
static LiveAsks gLive;
static uint32_t gNameServing=0;
static unsigned sends=0,publishes=0,stops=0;
static int transportResult=1;
static void note(const char *,...){}
static unsigned checks=0,mismatches=0,failed[1024]={};
#define REQUIRE(x) do{++checks;if(!(x)){std::fprintf(stderr,"fixture invariant line %d\n",__LINE__);std::abort();}}while(0)
#define EXPECT(x) do{++checks;if(!(x)){failed[mismatches]=__LINE__;++mismatches;}}while(0)
static int linkSendWmi(ScanLink &,uint8_t *,uint32_t n){if(!n||n>sizeof(gL8Out))std::abort();++sends;return transportResult;}
static void publishScan(IOService *,const ScanList &,bool){++publishes;}
static int stopScan(uint32_t){++stops;return 1;}
template<class F> static uint32_t liveEnd(F f){return f(gLive);}
#include "callbacks.inc"

static void reset(){
  gLink={};for(auto &entry:storage)entry={};gLink.scan.entries=storage;gLink.scan.capacity=8;gSta={};gArgs={};gUserControl={};gNameScan={};gLive={};
  gNameServing=0;gBgScan=gBgScanIdNow=gBgScanSeed=gBgScanCount=0;
  gBgScanDone=gBgScanRefused=false;gBgScanAt=gBgScanNext=0;
  gBgScanIdle=gBgSuspectSet=false;std::memset(gBgSuspect,0,sizeof(gBgSuspect));gBgScanQuickUntil=0;
  sends=publishes=stops=0;transportResult=1;gLink.request.channelCount=1;gLink.request.channels[0]=2412;
}
static void put32(uint8_t *p,uint32_t x){for(unsigned i=0;i<4;++i)p[i]=uint8_t(x>>(8*i));}
static std::array<uint8_t,28> event(uint32_t id,uint32_t type,uint32_t reason){
  std::array<uint8_t,28> e{};
  put32(e.data(),24u|uint32_t(kWmiTagScanEvent)<<kWmiTlvTagShift);
  put32(e.data()+4,type);put32(e.data()+8,reason);put32(e.data()+20,id);
  return e;
}
static bool notifyEvent(uint32_t id,uint32_t type,uint32_t reason){
  auto e=event(id,type,reason);
  return bgScanEvent(kWmiEvtScan,e.data(),uint32_t(e.size()));
}
static void addSyntheticEntries(){
  gLink.scan.count=2;gLink.scan.round=5;
  gLink.scan.entries[0].bssid[0]=2;gLink.scan.entries[0].bssid[5]=11;gLink.scan.entries[0].heardRound=3;
  gLink.scan.entries[1].bssid[0]=2;gLink.scan.entries[1].bssid[5]=22;gLink.scan.entries[1].heardRound=5;
}
static void arm(){gBgScan=kBgScanArmed;}
static void timerTests(){
  reset();gBgScan=kBgScanOver;gBgScanNext=100;
  bgScanTurn(nullptr,100,true,false,false);
  EXPECT(sends==0&&gBgScan==kBgScanOver); // no idle timer beside association
  reset();gBgScan=kBgScanOver;gBgScanNext=100;gBgScanQuickUntil=200;
  transportResult=0;bgScanTurn(nullptr,100,true,false,true);
  REQUIRE(sends==1&&gBgScan==kBgScanArmed&&gLink.scan.round==0);
  transportResult=1;bgScanTurn(nullptr,101,true,false,true);
  REQUIRE(sends==2&&gBgScan==kBgScanSent&&gLink.scan.round==1&&gBgScanNext==30101);
  reset();arm();gUserControl.stopped=true;bgScanTurn(nullptr,100,true,false,true);
  REQUIRE(sends==0);gUserControl.stopped=false;gUserControl.permitted=false;
  bgScanTurn(nullptr,100,true,false,false);REQUIRE(sends==0);
  gUserControl.permitted=true;
  bgScanTurn(nullptr,100,false,false,false);REQUIRE(sends==0);
  gNameScan.kind=1;
  bgScanTurn(nullptr,100,true,false,false);REQUIRE(sends==0);
  nameScanEnd(gNameScan);bgScanTurn(nullptr,101,true,false,false);
  REQUIRE(sends==1&&gBgScan==kBgScanSent); // initial or explicit arm still works
  reset();gBgScan=kBgScanOver;gBgScanNext=100;gBgScanQuickUntil=100;
  bgScanTurn(nullptr,100,true,false,true);
  REQUIRE(gBgScan==kBgScanSent&&gBgScanNext==120100); // strict quick expiry boundary
  reset();arm();gBgScanNext=1;gArgs.bgScanS=0;
  bgScanTurn(nullptr,10,true,false,true);
  REQUIRE(gBgScan==kBgScanSent&&gBgScanNext==0); // FC historical interval disabled
  reset();arm();bgScanTurn(nullptr,UINT64_MAX-100,true,false,true);
  EXPECT(gBgScanNext==UINT64_MAX);
  bgScanTurn(nullptr,UINT64_MAX-99,true,false,true);
  EXPECT(gBgScan==kBgScanSent); // elapsed time not overflowed deadline sum
  // Real weak-signal edge helper, not a firmware or radio sample.
  BeaconSignal signal;
  REQUIRE(!signal.update(-70,true)&&signal.update(kMacRoamTriggerDbm,true));
  REQUIRE(!signal.update(-90,true)&&!signal.update(-71,true)&&signal.update(-76,true));
  REQUIRE(!signal.update(-128,true)&&signal.read()==-76);
}
static void callbackTests(){
  reset();addSyntheticEntries();arm(); bgScanTurn(nullptr,100,true,false,true);
  const uint32_t id=gBgScanIdNow;
  auto e=event(id,kWmiScanEvCompleted,kWmiScanReasonCompleted);
  REQUIRE(!bgScanEvent(kWmiEvtScan,e.data(),uint32_t(e.size()-1))&&!gBgScanDone);
  REQUIRE(!bgScanEvent(0,e.data(),uint32_t(e.size()))&&!gBgScanDone);
  REQUIRE(notifyEvent(id,kWmiScanEvStarted,kWmiScanReasonCompleted)&&!gBgScanDone);
  REQUIRE(notifyEvent(id==kBgScanId?kBgScanId+1:kBgScanId,kWmiScanEvCompleted,kWmiScanReasonCompleted)&&!gBgScanDone);
  REQUIRE(notifyEvent(id,kWmiScanEvCompleted,kWmiScanReasonCompleted)&&gBgScanDone&&!gBgScanRefused);
  REQUIRE(notifyEvent(id,kWmiScanEvDequeued,kWmiScanReasonCancelled));
  EXPECT(!gBgScanRefused); // first matching terminal event wins
  gLink.scan.roundFrames=1;gLink.scan.entries[1].heardRound=gLink.scan.round;
  bgScanTurn(nullptr,103,true,false,true);
  EXPECT(publishes==1&&gLink.scan.count==1);
  reset();addSyntheticEntries();arm();bgScanTurn(nullptr,100,true,false,true);
  REQUIRE(notifyEvent(gBgScanIdNow,kWmiScanEvDequeued,kWmiScanReasonCancelled));
  REQUIRE(notifyEvent(gBgScanIdNow,kWmiScanEvCompleted,kWmiScanReasonCompleted));
  bgScanTurn(nullptr,101,true,false,true);
  EXPECT(!publishes&&gLink.scan.round==5); // terminal refusal cannot be replaced by success
  // A completed firmware event pending when a local stop wins cannot publish.
  reset();addSyntheticEntries();arm();bgScanTurn(nullptr,100,true,false,true);
  REQUIRE(notifyEvent(gBgScanIdNow,kWmiScanEvCompleted,kWmiScanReasonCompleted));
  bgScanTurn(nullptr,101,true,true,true);
  EXPECT(!publishes&&gLink.scan.round==5&&gBgScan==kBgScanOver);
  // Existing real userStopScans cancels the ride, aborts the round and arms
  // a next turn; next identifier differs from the old one.
  reset();uint8_t names[kScanNamesMax][kSsidMax]={},lens[kScanNamesMax]={};
  uint32_t count=0,serial=0;
  REQUIRE(liveAskAdd(gLive,names,lens,0)==1);
  REQUIRE(liveAskTake(gLive,true,false,false,names,lens,count,serial)==kLiveArmBg);
  arm();bgScanTurn(nullptr,100,true,false,true);
  const uint32_t old=gBgScanIdNow;
  REQUIRE(gLive.bgRide==1&&gLink.scan.round==1);
  userStopScans();
  REQUIRE(stops==1&&gLive.answered==1&&gLive.result==ECANCELED&&gBgScan==kBgScanArmed&&gLink.scan.round==0);
  REQUIRE(notifyEvent(old,kWmiScanEvCompleted,kWmiScanReasonCompleted)&&!gBgScanDone);
  bgScanTurn(nullptr,102,true,false,false); // reconnect explicit initial arm
  REQUIRE(gBgScan==kBgScanSent&&gBgScanIdNow!=old);
  REQUIRE(notifyEvent(old,kWmiScanEvCompleted,kWmiScanReasonCompleted)&&!gBgScanDone);
  REQUIRE(notifyEvent(gBgScanIdNow,kWmiScanEvCompleted,kWmiScanReasonCompleted)&&gBgScanDone);
  bgScanTurn(nullptr,103,true,false,false);
  REQUIRE(gBgScan==kBgScanOver);
  reset();
  REQUIRE(liveAskAdd(gLive,names,lens,0)==1);
  REQUIRE(liveAskTake(gLive,true,false,false,names,lens,count,serial)==kLiveArmBg);
  arm();transportResult=-1;
  bgScanTurn(nullptr,100,true,false,true);
  REQUIRE(gBgScan==kBgScanOver&&gLink.scan.round==0&&gLive.answered==1&&gLive.result==kLiveNoScanError);
  // Empty/deaf round never removes entries; current connected entry not
  // expired even after a nonempty round with older stamps.
  reset();addSyntheticEntries();arm();bgScanTurn(nullptr,100,true,false,true);
  REQUIRE(notifyEvent(gBgScanIdNow,kWmiScanEvCompleted,kWmiScanReasonCompleted));
  bgScanTurn(nullptr,101,true,false,true);REQUIRE(gLink.scan.count==2);
  reset();addSyntheticEntries();gSta.vdevUp=true;
  std::memcpy(gSta.bssid,gLink.scan.entries[0].bssid,6);
  arm();bgScanTurn(nullptr,100,true,false,false);gLink.scan.roundFrames=1;gLink.scan.entries[1].heardRound=gLink.scan.round;
  REQUIRE(notifyEvent(gBgScanIdNow,kWmiScanEvCompleted,kWmiScanReasonCompleted));
  bgScanTurn(nullptr,101,true,false,false);REQUIRE(gLink.scan.count==2);
}
static void nameAndBufferTests(){
  reset();uint8_t names[kScanNamesMax][kSsidMax]={},lens[kScanNamesMax]={};
  names[0][0]='X';lens[0]=1;lens[1]=kSsidMax+1;
  uint32_t count=0,serial=0;
  REQUIRE(liveAskAdd(gLive,names,lens,2)==1&&gLive.count==1);
  REQUIRE(liveAskTake(gLive,false,false,false,names,lens,count,serial)==kLiveBusy&&gLive.result==kLiveBusyError&&!gLive.count);
  names[0][0]='Y';lens[0]=1;
  REQUIRE(liveAskAdd(gLive,names,lens,2)==2);
  REQUIRE(liveAskTake(gLive,true,true,false,names,lens,count,serial)==kLiveIdle); // another scan busy
  REQUIRE(liveAskTake(gLive,true,false,false,names,lens,count,serial)==kLiveNames&&count==1&&serial==2);
  nameScanBegin(gNameScan,names,lens,count);
  REQUIRE(nameScanActive(gNameScan)&&gNameScan.nameCount==1);
  WmiScanRequest req;
  REQUIRE(nameScanRun(gNameScan,nullptr,0,100,10,req)==kNameScanSend);
  uint32_t id=req.scanId;
  REQUIRE(nameScanRun(gNameScan,nullptr,0,100,11,req)==kNameScanSend&&req.scanId==id&&!gNameScan.sent);
  WmiWriter w;
  uint8_t encoded[4096]{};
  uint32_t length=wmiBuildStartScan(w,encoded,sizeof(encoded),req);
  REQUIRE(length&&length<sizeof(encoded));
  REQUIRE(wmiBuildStartScan(w,encoded,length-1,req)==0);
  REQUIRE(wmiBuildStartScan(w,encoded,length,req)==length);
  nameScanSent(gNameScan,req,UINT64_MAX-100);
  REQUIRE(gNameScan.sent&&gNameScan.scanId==id);
  EXPECT(nameScanRun(gNameScan,nullptr,0,200,UINT64_MAX-99,req)==kNameScanWait);
  // Reset fixture cleanly because the old deadline wraps.
  nameScanEnd(gNameScan);
  nameScanBegin(gNameScan,names,lens,count);
  REQUIRE(nameScanRun(gNameScan,nullptr,0,100,10,req)==kNameScanSend);
  nameScanSent(gNameScan,req,10);
  WmiScanEvent ev{};ev.scanId=req.scanId==kNameScanId?kNameScanId+1:kNameScanId;
  ev.type=kWmiScanEvCompleted;ev.reason=kWmiScanReasonCompleted;
  REQUIRE(nameScanEvent(gNameScan,ev)&&!gNameScan.done);
  ev.scanId=req.scanId;ev.reason=kWmiScanReasonCancelled;
  REQUIRE(nameScanEvent(gNameScan,ev)&&gNameScan.done);
  EXPECT(gNameScan.ran==0); // cancellation not a successful result
  ev.reason=kWmiScanReasonCompleted;
  REQUIRE(nameScanEvent(gNameScan,ev));EXPECT(gNameScan.ran==0); // duplicate ignored
  nameScanStop(ECANCELED,"fixture");
  REQUIRE(!nameScanActive(gNameScan)&&gNameScan.nameCount==0&&gNameServing==0&&gLive.result==ECANCELED);
  for(const auto &n:gNameScan.names){
    REQUIRE(n.length==0);
    for(uint8_t ch:n.bytes)REQUIRE(ch==0);
  }
  REQUIRE(nameScanEvent(gNameScan,ev)&&!gNameScan.sent&&!gNameScan.done);
  names[0][0]='Z';lens[0]=1;
  nameScanBegin(gNameScan,names,lens,count);
  REQUIRE(nameScanRun(gNameScan,nullptr,0,100,100,req)==kNameScanSend);
  nameScanSent(gNameScan,req,100);
  ev.scanId=req.scanId;ev.type=kWmiScanEvCompleted;ev.reason=kWmiScanReasonCompleted;
  REQUIRE(nameScanEvent(gNameScan,ev)&&gNameScan.done&&gNameScan.ran==1);
  REQUIRE(nameScanEvent(gNameScan,ev)&&gNameScan.ran==1); // success also one-shot
  nameScanEnd(gNameScan);
}
// R1: independent accounting of terminal events. A duplicate never earns
// a second result and every requested/finished band has a classified outcome.
static void terminalSummaryTests(){
  for(unsigned first=0;first<3;++first)for(unsigned second=0;second<3;++second){
    NameScan n{};n.kind=1;n.sent=true;n.scanId=kNameScanId;
    const uint32_t types[]={kWmiScanEvDequeued,kWmiScanEvStartFailed,kWmiScanEvCompleted};
    WmiScanEvent ev{};ev.scanId=kNameScanId;ev.type=types[first];ev.reason=kWmiScanReasonCompleted;
    EXPECT(nameScanEvent(n,ev)&&n.done);
    EXPECT(n.ran==unsigned(first==2)&&n.refused==unsigned(first!=2)&&!n.late);
    ev.type=types[second];
    EXPECT(nameScanEvent(n,ev)&&n.ran+n.refused+n.late==1);
  }
}
// R2: zero previously means both wrapped serial and "no pending rider".
// Exercise user-visible completion on the real liveAsk* state machine.
static void serialWrapTests(){
  for(bool ran:{false,true})for(bool named:{false,true})for(bool busy:{false,true}){
    LiveAsks a{};a.serial=a.taken=a.answered=UINT32_MAX-1;
    uint8_t names[kScanNamesMax][kSsidMax]={},lens[kScanNamesMax]={};
    names[0][0]='Q';lens[0]=1;
    uint32_t count=0,serving=0;
    for(unsigned step=0;step<3;++step){
      const uint32_t want=step==0?UINT32_MAX:step;
      auto ticket=liveAskAdd(a,names,lens,named?1:0);
      EXPECT(ticket==want);
      auto state=liveAskTake(a,!busy,false,false,names,lens,count,serving);
      if(busy){EXPECT(state==kLiveBusy);}
      else if(named){EXPECT(state==kLiveNames);EXPECT(liveAskScanEnded(a,serving,ran)==want);}
      else {EXPECT(state==kLiveArmBg);EXPECT(liveAskBgEnded(a,ran)==want);}
      EXPECT(a.answered==want);
      EXPECT(a.result==(busy?kLiveBusyError:ran?0:kLiveNoScanError));
    }
  }
}
int main(){
  timerTests();callbackTests();nameAndBufferTests();unsigned c0=checks,m0=mismatches;terminalSummaryTests();
  unsigned c1=checks,m1=mismatches;serialWrapTests();
  std::printf("{\"terminal_checks\":%u,\"terminal_mismatches\":%u,\"wrap_checks\":%u,\"wrap_mismatches\":%u,\"other_mismatches\":%u,",c1-c0,m1-m0,checks-c1,mismatches-m1,m0);
  std::printf("\"checks\":%u,\"mismatches\":%u,\"failure_lines\":[",checks,mismatches);
  for(unsigned i=0;i<mismatches;++i)std::printf("%s%u",i?",":"",failed[i]);
  std::puts("]}");
  return mismatches?2:0;
}
