// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// FC offline portable display logic; no AUX, hardware, or target-side code.
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <vector>
#include "Y700Dp.h"
#include "DpRelock.h"
using namespace sm8750dp;
static unsigned long long checks=0,bad=0;
#define CHECK(q) do{++checks;if(!(q)){if(bad<5)std::fprintf(stderr,"behavior mismatch at %d\n",__LINE__);++bad;}}while(false)
using Bytes=std::array<uint8_t,128>;
static void sum(Bytes& b){unsigned n=0;b[127]=0;for(auto v:b)n+=v;b[127]=uint8_t(0-n);}
static void put16(uint8_t *b,uint16_t v){b[0]=uint8_t(v);b[1]=uint8_t(v>>8);}
static DpTiming hd(){return {148500,1920,280,88,44,1080,45,4,5,true,true};}
static void dtd(uint8_t *b,const DpTiming &t){
 put16(b,t.pixelKhz/10);b[2]=uint8_t(t.hActive);b[3]=uint8_t(t.hBlank);b[4]=uint8_t((t.hActive>>8)*16+(t.hBlank>>8));
 b[5]=uint8_t(t.vActive);b[6]=uint8_t(t.vBlank);b[7]=uint8_t((t.vActive>>8)*16+(t.vBlank>>8));
 b[8]=uint8_t(t.hSyncOffset);b[9]=uint8_t(t.hSyncWidth);b[10]=uint8_t((t.vSyncOffset%16)*16+t.vSyncWidth%16);
 b[11]=uint8_t((t.hSyncOffset/256)*64+(t.hSyncWidth/256)*16+(t.vSyncOffset/16)*4+t.vSyncWidth/16);
 b[17]=uint8_t((t.separateSync?24:0)+(t.hSyncPositive?2:0)+(t.vSyncPositive?4:0)+(t.interlaced?128:0));
}
static Bytes base(const DpTiming&t=hd()){
 Bytes b{};std::fill(b.begin()+1,b.begin()+7,255);
 const unsigned tag=(1<<10)|(2<<5)|3;b[8]=uint8_t(tag>>8);b[9]=uint8_t(tag);put16(b.data()+10,0x3456);
 b[18]=1;b[19]=4;b[21]=53;b[22]=30;b[24]=2;dtd(b.data()+54,t);sum(b);return b;
}
static bool equals(const DpTiming&a,const DpTiming&b){
 return a.pixelKhz==b.pixelKhz&&a.hActive==b.hActive&&a.hBlank==b.hBlank&&a.hSyncOffset==b.hSyncOffset&&a.hSyncWidth==b.hSyncWidth&&a.vActive==b.vActive&&a.vBlank==b.vBlank&&a.vSyncOffset==b.vSyncOffset&&a.vSyncWidth==b.vSyncWidth&&a.hSyncPositive==b.hSyncPositive&&a.vSyncPositive==b.vSyncPositive&&a.separateSync==b.separateSync&&a.interlaced==b.interlaced;
}
static EdidInfo parse(const Bytes &baseBlock,Bytes extension){
 auto b=baseBlock;b[126]=1;sum(b);sum(extension);std::array<uint8_t,256> all{};
 std::copy(b.begin(),b.end(),all.begin());std::copy(extension.begin(),extension.end(),all.begin()+128);
 EdidInfo out;CHECK(parseEdid(all.data(),all.size(),out)==EdidStatus::Ok);return out;
}
static void r31(){
 // Every field boundary crosses packed DTD byte/nibble positions. Test normal detailed timings with each sync flag.
 for(uint16_t w: {1920u,2560u,3840u})for(uint16_t h:{1080u,1440u,2160u})for(unsigned f=0;f<8;f++){
  DpTiming t{594000,w,1300,790,301,h,190,41,23,bool(f&1),bool(f&2),true,bool(f&4)};
  auto b=base(t);EdidInfo info;CHECK(parseEdid(b.data(),b.size(),info)==EdidStatus::Ok);CHECK(info.modeCount==1&&equals(info.modes[0].timing,t));
 }
}
static void r32(){
 for(unsigned a: {1u,13u,26u})for(unsigned b: {1u,17u,26u})for(unsigned c:{1u,24u,26u})
 for(unsigned x:{0u,40u,100u})for(unsigned y:{0u,25u,80u})for(unsigned rev:{3u,4u}){
  auto raw=base();unsigned tag=a*1024+b*32+c;raw[8]=uint8_t(tag/256);raw[9]=uint8_t(tag%256);
  put16(raw.data()+10,uint16_t(tag^0x6ee2));raw[19]=uint8_t(rev);raw[21]=uint8_t(x);raw[22]=uint8_t(y);sum(raw);
  EdidInfo info;CHECK(parseEdid(raw.data(),raw.size(),info)==EdidStatus::Ok);
  CHECK(info.manufacturer[0]==char('A'+a-1) && info.manufacturer[1]==char('A'+b-1) && info.manufacturer[2]==char('A'+c-1) && info.manufacturer[3]==0);
  CHECK(info.productCode==uint16_t(tag^0x6ee2));
  CHECK(info.widthMm==(x&&y?x*10:0)&&info.heightMm==(x&&y?y*10:0));
 }
}
static void r33(){
 for(bool type7:{false,true})for(unsigned revision:{0u,1u,2u})for(unsigned clock:{148500u,297000u,594000u})for(bool y420:{false,true}){
  const unsigned gran=type7?1:10;const unsigned dc=clock/gran-1;
  Bytes ext{};ext[0]=0x70;ext[1]=type7?0x20:0x13;ext[2]=23;ext[3]=1;
  ext[5]=type7?0x22:3;ext[6]=uint8_t(revision);ext[7]=20;
  auto *d=ext.data()+8;d[0]=uint8_t(dc);d[1]=uint8_t(dc>>8);d[2]=uint8_t(dc>>16);d[3]=uint8_t(y420?128:0);
  put16(d+4,3839);put16(d+6,559);put16(d+8,175|0x8000);put16(d+10,87);put16(d+12,2159);put16(d+14,89);put16(d+16,7);put16(d+18,9);
  unsigned checksum=0;for(unsigned j=1;j<28;j++)checksum+=ext[j];ext[28]=uint8_t(0-checksum);
  auto info=parse(base(),ext);CHECK(info.modeCount==2);
  CHECK(equals(info.modes[1].timing,{clock,3840,560,176,88,2160,90,8,10,true,false}));
  CHECK(info.modes[1].rgb==!(type7&&revision>=2&&y420));
 }
}
static void r34(){
 // CTA SVD duplicate advertisement and native flag do not duplicate a timing or mark VICs >64 native.
 for(unsigned v:{1u,4u,16u,63u,64u,95u,107u,193u}){
  Bytes e{};e[0]=2;e[1]=3;e[2]=8;e[4]=0x43;e[5]=uint8_t(v);e[6]=uint8_t(v<=64?v+128:v);e[7]=uint8_t(v);
  auto info=parse(base(),e);CHECK(info.hasVic(uint8_t(v)));CHECK(info.nativeVic(uint8_t(v))==(v<=64));
  CHECK(info.modeCount==(edid_detail::vicTiming(uint8_t(v)).pixelKhz?2u:1u));
 }
}
static void r35(){
 // CTA YCbCr420-only VDB (extended tag 0x0e) does not authorize a new RGB timing (even when a 4K framebuffer uses RGB565).
 for(uint8_t v:{93,95,97,96,105,116}){
  Bytes e{};e[0]=2;e[1]=3;e[2]=7;e[4]=0xe2;e[5]=0x0e;e[6]=v;
  auto info=parse(base(),e);CHECK(!info.hasVic(v));y700dp::filterModes(info);CHECK(info.modeCount==1);
  e[2]=9;e[7]=0x41;e[8]=v;auto both=parse(base(),e);CHECK(both.hasVic(v));y700dp::filterModes(both);
  const auto list=buildDpExternalModes(both,{810000,4},DpPixelFormat::Rgb8);CHECK(list.count==2);
 }
}
static void r36(){
 // 16.16 refresh rounding vs rational nearest (long double calculation, not implementation integer division).
 for(uint32_t clock:{74176,74250,148352,148500,296703,297000})for(uint16_t blank:{280,281,400,830})for(uint16_t vb:{40,45,50}){
  auto t=hd();t.pixelKhz=clock;t.hBlank=blank;t.vBlank=vb;EdidInfo info{};info.modeCount=1;info.modes[0]={t,0,true};
  auto table=buildDpExternalModes(info,{810000,4},DpPixelFormat::Rgb8);
  const long double pixels=static_cast<long double>(1920+blank)*(1080+vb);
  const auto expected=std::llround((clock*1000.L/pixels)*65536.L);
  CHECK(table.count==1);CHECK(table.modes[0].refresh16_16==expected);CHECK(table.modes[0].horizontal.backPorch==blank-88-44);
 }
}
static DpExternalTiming mode(DpTiming t){EdidInfo i{};i.modeCount=1;i.modes[0]={t,0,true};auto m=buildDpExternalModes(i,{810000,4},DpPixelFormat::Rgb8);CHECK(m.count==1);return m.modes[0];}
static void r37(){
 // Reused numeric timing ID: an explicit user timing is not silently treated as another raster or porch.
 auto a=mode(hd());auto t=hd();t.hSyncOffset=80;t.hSyncWidth=50;auto b=mode(t);
 for(bool reversed:{false,true}){
  DpExternalModes m{};m.count=2;m.modes[0]=reversed?b:a;m.modes[1]=reversed?a:b;
  auto want=y700dp::entry(a,m.timingId(reversed?1:0));CHECK(y700dp::select(m,want)==&m.modes[reversed?1:0]);
  auto stale=want;stale.id=m.timingId(reversed?0:1);CHECK(!y700dp::select(m,stale));
  stale=want;stale.polarity^=1;CHECK(!y700dp::select(m,stale));
  stale=want;stale.hfp++;stale.hbp--;CHECK(!y700dp::select(m,stale));
 }
}
static void r38(){
 // Initial connection: prefer established CTA 1080p60 even when listed after a higher-resolution mode; without it use best one-pixel rate.
 auto full=mode(hd());auto variant=hd();variant.pixelKhz=148350;auto near=mode(variant);
 auto hi=mode({594000,3840,560,176,88,2160,90,8,10,true,true});auto slow=mode({74250,1280,2020,1760,40,720,30,5,5,true,true});
 DpExternalTiming variants[]={full,near,hi,slow};
 std::array<unsigned,4> order{0,1,2,3};
 do{
  DpExternalModes m{};m.count=4;for(unsigned i=0;i<4;i++)m.modes[i]=variants[order[i]];
  const auto *pick=y700dp::select(m);CHECK(pick&&*pick==full);
  m={};m.count=3;unsigned n=0;for(unsigned i:order)if(i)m.modes[n++]=variants[i];
  pick=y700dp::select(m);CHECK(pick&&*pick==near);
 }while(std::next_permutation(order.begin(),order.end()));
}
static void r39(){
 // Failed secondary raster is hidden only for that exact timing. Same numeric ID with changed timing is eligible again.
 auto a=mode(hd());auto tt=hd();tt.hSyncOffset=80;auto alt=mode(tt);tt.hSyncOffset=72;auto newer=mode(tt);
 for(bool reconnect:{false,true})for(bool reuse:{false,true}){
  y700dp::Menu menu{};erhaidpext::Catalog ca{};ca.count=2;ca.activeId=1000;ca.items[0]=y700dp::entry(a,1000);ca.items[1]=y700dp::entry(alt,1001);
  menu.finish(ca,true);CHECK(ca.generation!=0);CHECK(menu.queue(ca.generation,1001));CHECK(menu.changing());
  auto failed=menu.begin(false);CHECK(failed==ca.items[1]);menu.finish(ca,false,failed);CHECK(!menu.changing()&&ca.count==1&&ca.activeId==1000);
  auto old=ca.generation;ca.count=2;ca.items[1]=reuse?y700dp::entry(newer,1001):failed;
  menu.finish(ca,reconnect);CHECK(ca.count==((reuse||reconnect)?2u:1u));
  if(reconnect||reuse)CHECK(ca.generation!=old);
  CHECK(menu.queue(ca.generation,1001)==(reuse||reconnect));
 }
}
static void r40(){
 // Recovery waits only inside unchanged generation; disconnect/topology change cancels even after a healthy read.
 using y700::dp::IrqSample;using y700::dp::waitStable;
 for(unsigned healthyAt=0;healthyAt<=16;++healthyAt)for(bool present:{false,true}){
  unsigned reads=0,sleeps=0;bool r=waitStable([&]{bool ok=reads++>=healthyAt;return IrqSample{true,present||ok,ok,false,false};},[]{return true;},[&](unsigned ms){CHECK(ms==100);sleeps++;});
  unsigned deadline=present?2:15;CHECK(r==(healthyAt<=deadline));CHECK(reads==std::min(healthyAt,deadline)+1&&sleeps+1==reads);
 }
 for(unsigned stop=0;stop<5;++stop)for(bool insideRead:{false,true})for(bool topology:{false,true}){
  unsigned now=0,reads=0;bool alive=true;
  bool r=waitStable([&]{++reads;if(now==stop&&insideRead&&!topology)alive=false;return IrqSample{true,true,false,topology&&now==stop,false};},
    [&]{return alive&&(topology||insideRead||now!=stop);},[&](unsigned){++now;});
  CHECK(!r);CHECK(reads<=3);CHECK(now<=2);
 }
}
int main(int argc,char **argv){
 if(argc!=2)return 3;
 const int n=std::atoi(argv[1]);switch(n){
 case 31:r31();break;case 32:r32();break;case 33:r33();break;case 34:r34();break;case 35:r35();break;case 36:r36();break;case 37:r37();break;case 38:r38();break;case 39:r39();break;case 40:r40();break;default:return 3;}
 std::printf("{\"checks\":%llu,\"mismatches\":%llu}\n",checks,bad);return bad?2:0;
}
