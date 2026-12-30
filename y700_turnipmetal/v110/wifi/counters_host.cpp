// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Synthetic ordinary Ethernet frames and worker-owned telemetry. No network or device APIs.
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>
#include "WifiDp.h"
using namespace sm8750wifi;

static unsigned checks=0, mismatches=0;
#define REQUIRE(c) do {++checks; if (!(c)) {std::fprintf(stderr,"unexpected fixture invariant at %d\n",__LINE__);std::abort();}} while(0)
#define EXPECT(c) do {++checks;if (!(c)) ++mismatches;} while(0)
static Dp gDp;
struct PowerLog { bool applied=false; unsigned changes=0; } static gPs;
struct StatusCounters {uint64_t associatedAt=0;unsigned eapolToPort=0,eapolDropped=0,toEn0=0,en0Dropped=0;} static gL8;
static std::string lastLog;
static std::vector<std::string> totalsLines;
static bool captureTotals=false;
static unsigned lines=0;
static __attribute__((format(printf,1,2))) void note(const char *format, ...) {
  char buffer[1024]; va_list va;
  va_start(va,format); int n=std::vsnprintf(buffer,sizeof(buffer),format,va);va_end(va);
  if(n<0||n>=int(sizeof(buffer)))std::abort();
  lastLog.assign(buffer,size_t(n));++lines;
  if(captureTotals)totalsLines.push_back(lastLog);
}
#include "rates.inc"

static void sample(uint64_t time,uint64_t rx,uint64_t tx,unsigned rxf,unsigned txf,unsigned ack=0,unsigned notAck=0) {
  gDp.st.rxBytes=static_cast<decltype(gDp.st.rxBytes)>(rx);gDp.st.txBytes=static_cast<decltype(gDp.st.txBytes)>(tx);
  gDp.st.rxFrames=rxf;gDp.st.txFrames=txf;gDp.st.txAcked=ack;gDp.st.txNotAcked=notAck;
  level8Rates(time,"fixture");
}
static void reset(){
  gRates={};gDp.st={};lastLog.clear();lines=0;
}
static bool rate(uint64_t ms,unsigned rx,unsigned tx){
  auto needle="over the last "+std::to_string(ms)+" ms: in "+std::to_string(rx)+" kbit/s";
  auto out="out "+std::to_string(tx)+" kbit/s";
  return lastLog.find(needle)!=std::string::npos && lastLog.find(out)!=std::string::npos;
}

static void statusTests(){
  const uint64_t total=UINT64_C(1)<<32;
  reset(); totalsLines.clear();captureTotals=true;
  const uint64_t rx=total+314,tx=2*total+628;
  gDp.st.rxBytes=static_cast<decltype(gDp.st.rxBytes)>(rx);gDp.st.txBytes=static_cast<decltype(gDp.st.txBytes)>(tx);
  statusTotals(100,"fixture");captureTotals=false;
  REQUIRE(totalsLines.size()==2);
  EXPECT(totalsLines[0].find(std::to_string(total+314)+" bytes")!=std::string::npos);
  EXPECT(totalsLines[1].find(std::to_string(2*total+628)+" bytes")!=std::string::npos);
}
static void rateTests(){
  const uint64_t limit=uint64_t(1)<<32;
  reset();
  sample(100,100,100,1,1);
  REQUIRE(lines==0);
  sample(110,1100,2100,2,2);
  REQUIRE(lines==1&&rate(10,800,1600));
  // Byte-counter rollover and a complete 4GiB lap: not restarts or truncation.
  reset();sample(100,limit-50,limit-100,1,1);
  sample(200,limit+150,limit+300,2,2);
  EXPECT(lines==1&&rate(100,16,32));
  reset();sample(500,10,100,1,1);
  sample(5500,limit+10,2*limit+100,2,2);
  EXPECT(lines==1&&rate(5000,unsigned(limit*8/5000),unsigned(2*limit*8/5000)));
  // Zero timestamp should be an epoch; duplicate or late status is not a
  // newer sample and must not erase or move the accepted baseline.
  reset();sample(0,0,0,0,0);sample(10,100,200,1,1);
  EXPECT(lines==1&&rate(10,80,160));
  reset();sample(50,100,200,1,1);sample(50,1000,2000,2,2);sample(49,50,50,0,0);
  EXPECT(lines==0);
  sample(60,1100,2200,3,3);
  EXPECT(lines==1&&rate(10,800,1600));
  // Reset one direction -> suppress both rates for that interval and accept
  // the fresh baseline. No negative unsigned subtraction after fallbacks.
  reset();sample(100,8000,6000,80,60,50,5);
  sample(101,7000,6010,81,61,51,6);
  REQUIRE(lines==0);sample(111,8000,8010,82,62,52,7);
  REQUIRE(lines==1&&rate(10,800,1600));
  reset();sample(10,10,10,1,1,10,10);sample(20,20,20,2,2,9,11);
  EXPECT(lines==0);sample(30,1020,2020,3,3,10,12);
  EXPECT(lines==1&&rate(10,800,1600));
  reset();sample(10,10,10,1,5);sample(20,30,30,2,4);
  EXPECT(lines==0);sample(30,1030,2030,3,5);
  EXPECT(lines==1&&rate(10,800,1600));
  // Valid no-new-bytes interval is a zero-rate observation, not a reset.
  reset();sample(10,10,20,1,2);sample(20,10,20,1,2);
  REQUIRE(lines==1&&rate(10,0,0));
  // Very large synthetic deltas: no uint64_t multiplication overflow, no
  // wrap of the uint32_t kbit/s public logging field.
  const uint64_t huge=UINT64_MAX;
  reset();sample(10,0,0,0,0);sample(11,huge,huge-1,1,1);
  EXPECT(lines==1&&rate(1,UINT32_MAX,UINT32_MAX));
  reset();sample(1,0,0,0,0);sample(huge,huge-2,huge-3,1,1);
  EXPECT(lines==1&&rate(huge-1,7,7));
}
#if CANDIDATE
static void arithmeticTests(){
  // Independently owned windows can be computed in parallel; this is not
  // evidence for multiple unsynchronized writes to the same driver instance.
  std::vector<unsigned> errors(4,0);
  std::vector<std::thread> jobs;
  for(unsigned idx=0;idx<errors.size();++idx)
    jobs.emplace_back([&,idx]{
      uint64_t x=1+idx; RateWindow w;
      for(unsigned i=0;i<20000;++i){
        x=x*6364136223846793005ull+1; uint64_t bytes=x;
        x=x*6364136223846793005ull+1; uint64_t ms=x|1;
        // Probe tiny denominators, near saturation, large denominators,
        // and arbitrary values in equal proportions.
        switch(i%4){case 0:ms=(ms%65536)+1;break;case 1:ms=(ms>>29)+1;break;
        case 2:ms=(ms>>36)+1;break;default:break;}
        __uint128_t oracle=(__uint128_t(bytes)*8)/ms;
        unsigned expected=oracle>UINT32_MAX?UINT32_MAX:unsigned(oracle);
        if(rateKbps(bytes,ms)!=expected)++errors[idx];
        DpStats snap{};
        if(rateObserve(w,snap,0).ms!=0||!w.valid)++errors[idx];
        snap.rxBytes=37;
        if(rateObserve(w,snap,0).ms!=0||w.rxBytes!=0)++errors[idx];
        auto fresh=rateObserve(w,snap,1);
        if(fresh.ms!=1||fresh.rx!=296||w.rxBytes!=37)++errors[idx];
        w={};
      }
    });
  for(auto &job:jobs)job.join();
  for(unsigned e:errors){ checks+=80000; mismatches+=e; }
}
#endif
// The virtual ring fixture only submits ordinary synthetic Ethernet traffic.
// Based on the repository's public dp_host.cpp ring setup.
static void wr32(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;++i)p[i]=uint8_t(v>>(i*8));}
struct Chip{std::map<uint32_t,uint32_t> regs;};
static uint32_t chipRead(void *c,uint32_t address){auto &m=static_cast<Chip *>(c)->regs;return m.count(address)?m[address]:0;}
static void chipWrite(void *c,uint32_t address,uint32_t value){static_cast<Chip *>(c)->regs[address]=value;}
static void fillRx(HttRx &rx, Dp &dp, unsigned cookie, unsigned slot, const std::vector<uint8_t> &frame, bool done=true) {
  uint8_t *va=rx.refillVa[cookie];
  std::memset(va,0,kRxBufferBytes);
  wr32(va+kRxDescInfo14,done?kRxDescMsduDone:0);
  wr32(va+kRxDescInfo13,0);
  const uint32_t info=kRxDescFirstMsdu|kRxDescLastMsdu;
  va[kRxDescInfo5]=uint8_t(info);va[kRxDescInfo5+1]=uint8_t(info>>8);
  wr32(va+kRxDescInfo10,uint32_t(frame.size())&kRxDescMsduLenMask);
  wr32(va+kRxDescInfo11,kRxDecapEthernet<<kRxDescDecapShift);
  std::memcpy(va+kRxDescBytes,frame.data(),frame.size());
  uint8_t *e=dp.reo.va+slot*dp.reo.words*4;
  std::memset(e,0,dp.reo.words*4);
  const uint64_t bus=rx.refillBus[cookie];
  wr32(e,uint32_t(bus));wr32(e+4,(uint32_t(bus>>32)&0xffu)|kDpRbmSw1<<8|cookie<<12);
  wr32(e+16,kDpMsduFirst|kDpMsduLast|(uint32_t(frame.size())&kDpMsduLenMask)<<kDpMsduLenShift);
}
static void dpTests(){
  constexpr uint32_t bytes=32u<<20;
  uint8_t *memory=static_cast<uint8_t *>(std::aligned_alloc(1u<<20,bytes));REQUIRE(memory!=nullptr);
  Arena arena;arenaInit(arena,memory,0x123400000ull,bytes);
  HttRx rx;REQUIRE(httPlan(rx,arena,true));httFill(rx);
  Dp dp;
  REQUIRE(dpPlan(dp,arena,&rx));
  Chip chip;ChipIo io{&chip,chipRead,chipWrite};dpProgram(dp,io,0x120c01000ull);
  REQUIRE(dp.programmed);
  auto &refill=rx.ring[kHttRefill];refill.announced=true;
  *refill.tail=20*refill.entryWords;
  std::vector<uint8_t> frame(314,0x11);
  frame[0]=2;frame[6]=2;frame[12]=0x08;frame[13]=0; // synthetic type 0x0800
  unsigned delivered=0;
  auto deliver=[&](uint32_t kind,const uint8_t *f,uint32_t length,uint32_t){
    REQUIRE(kind==kDpRxEthernet&&length==frame.size()&&std::memcmp(f,frame.data(),length)==0);++delivered;
  };
  const uint64_t near=(1ull<<32)-100;
  dp.st.rxBytes=near;dp.st.txBytes=near;
  unsigned s=dp.reo.ours;
  fillRx(rx,dp,5,s,frame);
  *dp.reo.theirs=((s+1)%dp.reo.entries)*dp.reo.words;
  REQUIRE(dpPoll(dp,io,deliver)==1&&delivered==1);
  EXPECT(dp.st.rxBytes==near+frame.size());
  auto accepted=dp.st.rxBytes;
  REQUIRE(dpPoll(dp,io,deliver)==0&&delivered==1&&dp.st.rxBytes==accepted);
  // Receive a not-yet-complete status: do not add any bytes to the total.
  s=dp.reo.ours;fillRx(rx,dp,6,s,frame,false);
  *dp.reo.theirs=((s+1)%dp.reo.entries)*dp.reo.words;
  REQUIRE(dpPoll(dp,io,deliver)==1&&delivered==1&&dp.st.rxBytes==accepted);
  REQUIRE(!dpStageTx(dp,frame.data(),uint32_t(frame.size()))&&dp.st.txBytes==near);
  dpTxSetup(dp,io,1,kDpPdevSingle,0,0);
  REQUIRE(dpStageTx(dp,frame.data(),uint32_t(frame.size())));
  EXPECT(dp.st.txBytes==near+frame.size());
  auto sent=dp.st.txBytes;
  REQUIRE(!dpStageTx(dp,frame.data(),1)&&dp.st.txBytes==sent);
  REQUIRE(dpStageTx(dp,frame.data(),uint32_t(frame.size())));
  EXPECT(dp.st.txBytes==near+2*frame.size());
  std::free(memory);
}
int main(){
  statusTests();
  rateTests();
#if CANDIDATE
  arithmeticTests();
#endif
  dpTests();
  std::printf("{\"checks\":%u,\"mismatches\":%u}\n",checks,mismatches);
  return mismatches?2:0;
}
