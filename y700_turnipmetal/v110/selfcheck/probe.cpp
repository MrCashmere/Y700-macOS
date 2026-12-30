// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Offline behavioral oracles; compile exactly one generated FC source role per invocation.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
static unsigned long long checks=0,bad=0;
#define TEST(x) do {++checks; if(!(x)){if(bad<3)std::fprintf(stderr,"behavior mismatch line %d\n",__LINE__);++bad;}}while(false)
#if ROUND==3
#include "DpLinkTrain.h"
using namespace sm8750dp;
static void run(){
 for(unsigned rate:{162000u,270000u,540000u,810000u}) for(unsigned n:{1u,2u,4u}){
  uint64_t denom=uint64_t(rate)*8*n;
  unsigned edge=unsigned(denom*62/(24*64));
  for(unsigned px:{25175u,148500u,edge-1,edge,edge+1}) for(unsigned flags=0;flags<16;++flags){
   DpTiming m{px,1920,280,88,44,1080,45,4,5,bool(flags&1),bool(flags&2),bool(flags&4),bool(flags&8)};
   DpMsaTu s{};s.hTotal=3;s.validSymbolsNumerator=13;s.mvid=1;
   bool fits=px<=edge&&(flags&4)&&!(flags&8);
   TEST(computeDpMsaTu(m,{rate,n},s)==fits);
   if(!fits){TEST(s.hTotal==0 && s.validSymbolsNumerator==0 && s.mvid==0 && s.tuSize==0);continue;}
   uint64_t num=uint64_t(px)*1536;
   TEST(s.mvid==(uint64_t(px)*32768+rate/2)/rate && s.nvid==32768);
   TEST(s.tuSize==64 && s.validSymbols==num/denom+(num%denom!=0));
   TEST(s.validSymbolsFloor==num/denom && s.validSymbolsNumerator==num%denom && s.validSymbolsDenominator==denom);
   TEST(s.hTotal==2200 && s.hStart==192 && s.hActive==1920 && s.hSyncWidth==44 && s.hBlank==280);
   TEST(s.vTotal==1125 && s.vStart==41 && s.vActive==1080 && s.vSyncWidth==5 && s.vBlank==45);
   TEST(s.hSyncPositive==bool(flags&1) && s.vSyncPositive==bool(flags&2) && s.misc0==32 && s.misc1==0);
  }
 }
}
#elif ROUND==4
#include "Layout.h"
using namespace y700frame;
static uint64_t aligned(uint64_t x,unsigned n){return x/n*n+(x%n?n:0);}
static void run(){
 for(uint64_t w:{952,1524,1904,1920,2560,3840}) for(uint64_t h:{1080,1520,2160,2434,3040}){
  uint64_t pitch=aligned(w*4,256), flagsPitch=aligned(aligned(w,16)/16,64);
  uint64_t flags=aligned(flagsPitch*aligned(aligned(h,4)/4,16),4096), total=flags+aligned(pitch*aligned(h,16),4096);
  for(uint64_t off:{0,1,4096,8192}) for(unsigned type:{0u,2u,3u,4u}) for(int diff:{-1,0,1}){
   bool tileDesc=type>=3;
   SurfacePlane p{off,w,h,tileDesc?aligned(w,16)/16*1024:pitch,tileDesc?1024u:4u,tileDesc?256u:1u,type,1,off+total+diff};
   auto v=classify(p);bool tiled=type!=0 && off%4096==0 && diff>=0;
   TEST(v.layout==(tiled?Layout::ubwc:tileDesc?Layout::invalid:Layout::linear));
   if(tiled){TEST(v.width==w && v.height==h && v.pitch==pitch && v.flagsPitch==flagsPitch);TEST(v.flagsBytes==flags && v.bytes==total && v.offset==off);}
   if(!type){p.surfaceBytes=off+(h-1)*pitch+w*4;TEST(bgraRowsFit(p));--p.surfaceBytes;TEST(!bgraRowsFit(p));}
  }
  uint64_t budget=1904ull*3040*4-48*h;
  for(uint64_t bytes:{total-1,total,budget-1,budget,budget+1}){
   bool ok=w>=952&&w<=1904&&!(w%2)&&h>=1520&&h<=3040&&bytes>=total&&bytes<=budget;
   TEST(panelUpscale(w,h,bytes)==ok);
  }
 }
}
#elif ROUND==5
#include "Hazards.h"
struct Mem{std::atomic<uint64_t> _place{0}; bool _tracked=true;};
static void run(){
 for(unsigned s=0;s<UnitCount;++s) for(unsigned t=0;t<UnitCount;++t) for(unsigned f=0;f<32;++f){
  bool priorWrite=f&1,nextWrite=f&2,differentEncoder=f&4,same=f&8,tracked=f&16;
  Mem a,b;a._tracked=b._tracked=tracked;HazardTracker<Mem> ht;ht.beginEncoder();
  Units src=Units(1u<<s),dst=Units(1u<<t);ht.access(&a,priorWrite?0:src,priorWrite?src:0);TEST(ht.take().empty());
  if(differentEncoder)ht.beginEncoder();else ht.beginScope();
  ht.access(same?&a:&b,nextWrite?0:dst,nextWrite?dst:0);
  Barrier ref{};if(same && (!differentEncoder || tracked) && (priorWrite || nextWrite))ref.waits[s]=dst;
  TEST(ht.take()==ref);TEST(ht.take().empty());
  int seen=0;ht.forEach([&](Mem *p,bool written){++seen;TEST(written==(p==&a?(priorWrite||(same&&nextWrite)):nextWrite));});
  TEST(seen==(same?1:2));TEST(ht.accessed(&a)&&ht.accessed(&b)==!same);
  ht.clear();TEST(!ht.accessed(&a) && !ht.accessed(&b) && ht.take().empty());
 }
}
#elif ROUND==7
#include "ChargeContract.h"
static void run(){
 constexpr uint64_t ttl=SM8750_CONTRACT_FRESH_MS;
 for(uint64_t stamp:std::array<uint64_t,5>{0,1,ttl,10000000000ull,UINT64_MAX-ttl-1}) for(unsigned f=0;f<8;++f){
  Sm8750ChargeContract c{};c.valid=f&1;c.status_valid=(f>>1)&1;c.notify_pending=(f>>2)&1;c.updated_ms=stamp;
  for(uint64_t now:std::array<uint64_t,7>{0,stamp?stamp-1:0,stamp,stamp+1,stamp+ttl-1,stamp+ttl,stamp+ttl+1}){
   bool fresh=now>=stamp&&now<=stamp+ttl&&!(f&4);
   TEST(bool(sm8750_contract_fresh(&c,now))==(fresh&&bool(f&1)));
   TEST(bool(sm8750_contract_status_fresh(&c,now))==(fresh&&bool(f&2)));
  }
 }
}
#elif ROUND==8
#include "UfsAsyncQueue.h"
static void run(){
 for(unsigned count=1;count<=32;++count){
  UfsSlotPool p;p.init(count);std::array<bool,32> used{};unsigned cap=count>1?count-1:1,peak=0;uint32_t rng=count;
  for(unsigned step=0;step<768;++step){
   rng=rng*1664525+1013904223;unsigned op=(rng>>23)%4;bool held=!!(rng&64);
   unsigned busy=unsigned(std::count(used.begin(),used.end(),true)),first=0;while(first<cap&&used[first])++first;
   if(op==0){int want=held||first==cap?-1:int(first);TEST(p.tryAlloc(held)==want);if(want>=0)used[first]=true;}
   else if(op==1){std::array<unsigned,32> out;out.fill(123);auto expected=out;unsigned want=(rng>>11)%(cap+2);
    bool ok=!held&&want>0&&want<=cap-busy;TEST(p.tryAllocBatch(want,out.data(),held)==ok);
    if(ok)for(unsigned i=0,j=0;i<cap&&j<want;++i)if(!used[i]){expected[j++]=i;used[i]=true;}
    TEST(out==expected);
   }else{unsigned slot=(rng>>12)%count;TEST(p.free(slot)==used[slot]);used[slot]=false;}
   busy=unsigned(std::count(used.begin(),used.end(),true));peak=std::max(peak,busy);
   TEST(p.busy==busy && p.freeCount()==cap-busy && p.isIdle()==(busy==0));TEST(p.peak==peak && p.recoverySlot==count-1);
   uint32_t mask=0;for(unsigned i=0;i<cap;++i)if(!used[i])mask|=1u<<i;TEST(p.freeMask==mask);
  }
 }
}
#else
#error Unknown round
#endif
int main(){run();std::printf("{\"round\":%d,\"checks\":%llu,\"mismatches\":%llu}\n",ROUND,checks,bad);return bad?2:0;}
