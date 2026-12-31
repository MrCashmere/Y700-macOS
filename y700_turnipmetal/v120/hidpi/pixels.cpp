// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#include <cstring>
#include "Frame.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace fc120dp;
static unsigned checks=0;
#define CHECK(x) do {++checks; if(!(x)){std::fprintf(stderr,"%d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
struct Sink {
  Ticket live{3,1001,11}; bool capable=true,held=false,quarantined=false,shortSlot=false,lostAtCommit=false;
  int expireRow=-1; unsigned asks=0,reserves=0,discards=0,commits=0; Commit status=Commit::Shown;
  std::vector<uint8_t> visible{37},next;
  bool fc8Ready(){return capable;}
  bool current(Ticket t){++asks;if(expireRow>=0 && asks==unsigned(expireRow))++live.generation;return t==live;}
  bool reserve(Ticket,Size d,Slot& s){if(held||quarantined)return false; ++reserves;held=true;auto p=erhaidpext::scanoutPitch(d.w,d.h);
    next.assign(size_t(p)*d.h+33,0x5a);s={next.data()+16,shortSlot?1:size_t(p)*d.h,p,d};return true;}
  void discard(Ticket){CHECK(held);++discards;held=false;}
  Commit commit(Ticket t){CHECK(held);held=false;++commits;if(lostAtCommit)++live.generation;
    if(live!=t)return Commit::Stale;
    if(status==Commit::Shown)visible.swap(next);
    if(status==Commit::LatchUnknown)quarantined=true;
    return status;}
};
static uint32_t key(unsigned x,unsigned y){return 0xff000000|((x*7+y*3)&255)<<16|((x/3+y*11)&255)<<8|((x*5+y/7)&255);}
static unsigned mix(unsigned a,unsigned b,unsigned w){return (a*(256-w)+b*w+128)/256;}
struct Range {unsigned a,b,w;};
static Range refaxis(unsigned at,unsigned src,unsigned dst){
  long long n=(2LL*at+1)*src*256/(2*dst)-128;
  if(n<0)return {0,0,0};
  if(n>=256LL*(src-1))return {src-1,src-1,0};
  return {unsigned(n/256),unsigned(n/256+1),unsigned(n%256)};
}
static uint32_t oracle(unsigned x,unsigned y,Size in,Size d){
  auto p=refaxis(x,in.w,d.w),q=refaxis(y,in.h,d.h);uint32_t word=0xff000000;
  for(unsigned k=0;k<24;k+=8){auto c=[&](unsigned a,unsigned b){return (key(a,b)>>k)&255;};
    word|=mix(mix(c(p.a,q.a),c(p.b,q.a),p.w),mix(c(p.a,q.b),c(p.b,q.b),p.w),q.w)<<k;}
  return word;
}
struct Test {
  Sink sink; erhaidpext::Catalog c{}; Size src,dst; uint32_t logical,native=1001;
  std::vector<uint32_t> data,raw,a,b,line;std::vector<gopscale::Axis> map;
  gopcompose::Tables tables{};Inputs in{};Scratch scratch{};
  Test(Size s,Size d,bool alias):src(s),dst(d),logical(1001|(alias?y700v120::Double:0)){
    c.generation=3;c.activeId=1001;c.count=2;c.items[0]={1000,1920,1080,60,148500000,88,44,148,4,5,36};c.items[1]={1001,d.w,d.h,60,241500000,48,32,80,3,5,33};
    unsigned stride=s.w+3;data.resize(size_t(stride)*s.h,0x5a5a5a5a);
    for(unsigned y=0;y<s.h;y++)for(unsigned x=0;x<s.w;x++)data[size_t(stride)*y+x]=key(x,y);
    in={reinterpret_cast<const uint8_t*>(data.data()),data.size()*4,size_t(stride)*4,s,Format::LinearBGRA8};
    raw.resize(s.w);a.resize(s.w);b.resize(s.w);line.resize(d.w);map.resize(d.w);
    scratch={raw.data(),a.data(),b.data(),line.data(),map.data(),s.w,d.w};
  }
  Result run(){return presentLogical(sink,c,native,logical,{3,1001,11},in,scratch,tables);}
  void pixels(){
    CHECK(run()==Result::Shown);auto &v=sink.visible;
    CHECK(std::all_of(v.begin(),v.begin()+16,[](auto n){return n==0x5a;}));
    CHECK(std::all_of(v.end()-17,v.end(),[](auto n){return n==0x5a;}));
    for(unsigned y=0;y<dst.h;y++)for(unsigned x=0;x<dst.w;x++){
      uint32_t z=oracle(x,y,src,dst);
      auto ptr=v.data()+16+size_t(erhaidpext::scanoutPitch(dst.w,dst.h))*y;
      if(erhaidpext::rgb565(dst.w,dst.h)){uint16_t p;std::memcpy(&p,ptr+x*2,2);
        CHECK(p==(((z>>19)&31)<<11|((z>>10)&63)<<5|((z>>3)&31)));}
      else {uint32_t p;std::memcpy(&p,ptr+x*4,4);CHECK(p==z);}
    }
  }
};
int main(){
  {Test q({5119,2880},{2560,1440},true);q.pixels();}
  {Test q({5120,2880},{2560,1440},true);q.pixels();}
  {Test u({6400,3600},{3840,2160},false);u.pixels();}
  // Tiny active raster still uses real FC scanout admission: preserve the last
  // front for late failures, not just a return code.
  for(unsigned k=0;k<14;k++){
    Test t({1279,960},{640,480},true);auto &s=t.sink;auto prior=s.visible;
    Result result=Result::Unsupported;
    switch(k){
      case 0:s.capable=false;break;
      case 1:t.in.format=Format::Tiled;break;case 2:t.in.format=Format::Compressed10;break;case 3:t.in.format=Format::NV12;break;
      case 4:t.in.length=t.in.stride*(t.src.h-1)+t.src.w*4-1;break;
      case 5:t.in.stride=t.src.w*4-1;break;
      case 6:s.shortSlot=true;result=Result::NoSpace;break;
      case 7:t.scratch.sourceCapacity--;result=Result::NoSpace;break;
      case 8:s.expireRow=300;result=Result::Stale;break;
      case 9:s.lostAtCommit=true;result=Result::Stale;break;
      case 10:s.status=Commit::LatchUnknown;result=Result::Pending;break;
      case 11:t.c.generation++;result=Result::Stale;break;
      case 12:t.c.activeId=1000;result=Result::Stale;break;
      case 13:t.native=1000;result=Result::Stale;break;
    }
    CHECK(t.run()==result);CHECK(s.visible==prior);CHECK(!s.held);if(k==10){CHECK(s.quarantined);CHECK(t.run()==Result::Pending);CHECK(s.reserves==1);}
    if(k==8||k==6)CHECK(s.discards==1&&!s.commits);
    if(k==9)CHECK(!s.discards&&s.commits==1);
  }
  std::printf("PASS FC8 staged framebuffer: 17 scenarios; 15,667,200 exact pixels; %u observations\n",checks);
}
