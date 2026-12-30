// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Ordinary media host fixtures. The included headers are exact staged source.
// No I/O, drivers, device files, firmware, Apple frameworks, or live audio/video.
#include <algorithm>
#include <any>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include <vector>
#include "AudioControlNotification.h"
#include "AudioDataSource.h"
#include "AudioLevelDictionary.h"
#include "AudioTiming.h"
#include "OutputVolume.h"
#include "Sm8750AudioReach.h"
#include "CameraLease.h"
#include "ErhaiCameraIsp.h"
#include "VideoLoad.h"
#include "VideoBuffers.h"
#include "VideoStreamState.h"

static unsigned checks=0, bad=0, id=0;
#define C(e) do { ++checks; if (!(e)) { if (bad<6) std::fprintf(stderr,"R%u line %d: %s\n",id,__LINE__,#e); ++bad; } } while (0)
constexpr uint32_t tag(const char (&s)[5]) {return uint32_t(s[0])<<24|uint32_t(s[1])<<16|uint32_t(s[2])<<8|uint32_t(s[3]);}
static void R391() {
 // Construct the wire body independently in little-endian; compare entire
 // object, including all zero padding and unpopulated fields. Mach header stub (user ABI).
 for (unsigned port:{1u,42u,1000u}) for (unsigned control:{1u,2u,3u}) for(unsigned v:{0u,31u,100u}) {
  Sm8750Audio2NotificationMessage m;std::memset(&m,0xA5,sizeof m);
  sm8750_audio_control_notification(&m,port,control,v);
  std::array<unsigned char,64> ref{};
  auto store=[&](unsigned at,uint32_t w){for(unsigned i=0;i<4;++i)ref[at+i]=uint8_t(w>>(8*i));};
  store(0,19);store(4,64);store(8,port);store(28,1);
  store(32,control);store(36,tag("cval"));store(40,v);
  C(sizeof m==ref.size());C(std::memcmp(&m,ref.data(),ref.size())==0);
 }
}
// Collection fixture: by-value retained contents, explicit constructor and
// release ledger. Does not emulate CF/IOKit reference counting or serialization.
namespace collection {
struct Faults {unsigned alloc=0,op=0,live=0,failAlloc=0,failOp=0;bool allowAlloc(){++alloc;return !failAlloc||alloc!=failAlloc;}bool allowOp(){++op;return !failOp||op!=failOp;}};
static Faults f;
template<class T> static T* create(T v){if(!f.allowAlloc())return nullptr;++f.live;return new T(std::move(v));}
template<class T> static void destroy(T*p){--f.live;delete p;}
struct Number {uint64_t value;unsigned width;static Number* withNumber(uint32_t v,unsigned w){return create(Number{v,w});}void release(){destroy(this);}};
struct String {std::string value;static String* withCString(const char*s){return create(String{s});}void release(){destroy(this);}};
struct Array {
 std::vector<std::any> entries;
 static Array* withCapacity(unsigned){return create(Array{});}
 template<class T>bool setObject(T*p){if(!f.allowOp())return false;entries.emplace_back(*p);return true;}
 void release(){destroy(this);}
};
struct Dict {
 std::map<std::string,std::any> fields;
 static Dict* withCapacity(unsigned){return create(Dict{});}
 template<class T>bool setObject(const char* k,T*p){if(!f.allowOp())return false;fields[k]=*p;return true;}
 void release(){destroy(this);}
 Number number(const char*k)const{return std::any_cast<Number>(fields.at(k));}
 const Array& array(const char*k)const{return std::any_cast<const Array&>(fields.at(k));}
};
static bool num(Dict*d,const char*k,uint64_t v,unsigned w=32){Number n{v,w};return d->setObject(k,&n);}
static void add(Array& a,unsigned index,bool input){bool ro=true;erhai_audio_add_data_source<Dict,Number,String>(&a,index,input,&ro,[](Dict*d,const char*k,uint32_t v){return num(d,k,v);});}
}
static void R392(){
 using namespace collection;
 for (bool firstInput:{false,true}) {
  f={};Array a;add(a,31,firstInput);add(a,39,!firstInput);
  C(a.entries.size()==2&&f.live==0);
  for(unsigned i=0;i<2;++i){
   bool input=i?!firstInput:firstInput;auto& d=std::any_cast<const Dict&>(a.entries[i]);
   C(d.number("control ID").value==(i?39u:31u));
   C(d.number("scope").value==(input?tag("inpt"):tag("outp")));
   C(d.number("base class").value==tag("slct")&&d.number("class").value==tag("dsrc"));
   C(std::any_cast<bool>(d.fields.at("read only")));
   auto props=d.array("property selectors").entries;C(props.size()==3);
   if(props.size()==3){C(std::any_cast<Number>(props[0]).value==tag("scci"));C(std::any_cast<Number>(props[1]).value==tag("scai"));C(std::any_cast<Number>(props[2]).value==tag("scin"));}
   auto& choice=std::any_cast<const Dict&>(d.array("selectors").entries.at(0));
   C(choice.number("value").value==d.number("value").value);
   C(std::any_cast<String>(choice.fields.at("name")).value==(input?"Internal Microphone":"Internal Speakers"));
  }
 }
}
static void R393(){
 using namespace collection;
 // Data-source construction has eight factory calls; fail each independently.
 f={};Array success;add(success,47,true);unsigned n=f.alloc;C(n==8&&f.live==0);
 for(unsigned i=1;i<=n;++i){f={};f.failAlloc=i;Array a;a.entries.emplace_back(17u);add(a,47,true);C(a.entries.size()==1);C(std::any_cast<unsigned>(a.entries[0])==17);C(f.live==0);}
}
static void R394(){
 using namespace collection;
 // All setters, from selector child insertion through caller array append,
 // refuse a single insertion in turn. Existing route never gets replaced.
 f={};Array success;add(success,19,false);unsigned n=f.op;C(n==16&&f.live==0);
 for(unsigned i=1;i<=n;++i){f={};f.failOp=i;Array a;a.entries.emplace_back(71u);add(a,19,false);C(a.entries.size()==1);C(std::any_cast<unsigned>(a.entries[0])==71);C(f.live==0);}
}
static void R395(){
 using namespace collection;
 for(unsigned channels:{1u,2u})for(unsigned value:{0u,25u,71u,100u}){
  f={};Dict d;
  C((sm8750_audio_level_dictionary<Dict,Array>(&d,value,num,channels)));
  C(d.number("left channel").value==1&&d.number("right channel").value==channels);
  for(const char*k:{"left value","center value","right value"})C(d.number(k).value==value&&d.number(k).width==32);
  C(!d.fields.count("integer steps")&&!d.fields.count("start db value"));
  C(d.array("range map").entries.size()==1&&f.live==0);
 }
}
static void R396(){
 using namespace collection;
 // Both curve constructors must leave the outer dictionary intact if either
 // needed child allocation fails (only factory failure, not setter failure).
 for(bool input:{false,true})for(unsigned fail:{1u,2u}){
  f={};f.failAlloc=fail;Dict d;d.fields["persistent"]=Number{99,32};
  const bool ok=input?sm8750_audio_level_dictionary<Dict,Array>(&d,10,num,1):erhai_output_level_dictionary<Dict,Array>(&d,20,num,2);
  C(!ok&&d.fields.size()==1&&d.number("persistent").value==99&&f.live==0);
 }
}
static void R397(){
 // Real published HAL modulus and 5/10 ms batch contract: switching cadence
 // must preserve zero-time period, I/O ring, engine latency and safety.
 for(unsigned mode:{0u,1u,2u,99u,0xffffffffu}) {
  const auto*p=sm8750_audio_timing_profile(mode);
  C(p->periodFrames==(mode==1?480u:240u));
  C(p->ringFrames==7680&&p->zeroTimePeriod==7680&&p->ioBufferFrames==7680);
  C(p->latency==240&&p->safetyOffset==480);
  C((p->periodFrames*1000)/48000==(mode==1?10u:5u));
  C(p->ringFrames%p->periodFrames==0);
 }
}
static double fixed(uint64_t x){return double(int32_t(x>>32))+std::ldexp(double(uint32_t(x)),-32);}
static void R398(){
 using namespace collection;
 // Input and output curves have independent transfer functions and dB ranges.
 // This checks both emitted source dictionaries side by side, not actual HAL.
 for(unsigned level:{1u,6u,50u,99u,100u}){
  f={};Dict in,out;
  C((sm8750_audio_level_dictionary<Dict,Array>(&in,level,num,1)));
  C((erhai_output_level_dictionary<Dict,Array>(&out,level,num,2)));
  C(in.number("transfer function").value==0&&out.number("transfer function").value==5);
  for(auto *d:{&in,&out}){
   auto &r=std::any_cast<const Dict&>(d->array("range map").entries.at(0));
   double start=fixed(r.number("start db value").value),step=fixed(r.number("db per step").value);
   double floor=d==&in?-36.0:-60.0;
   C(start==floor&&step>0&&std::abs(step+floor/100)<1e-7&&start+100*step<=0);
   C(r.number("integer steps").value==100&&r.number("db per step").width==64&&r.number("start db value").width==64);
  }
  C(f.live==0);
 }
}
static std::vector<uint8_t> channels(unsigned n){
 switch(n){case 1:return {1};case 2:return {1,2};case 4:return {1,2,4,5};case 8:return {1,2,6,3,4,5,8,9};default:return {};}
}
static void R399(){
 for(unsigned n:{0u,1u,2u,3u,4u,5u,6u,7u,8u,9u}){
  std::array<uint8_t,12> a,w;a.fill(0xb7);w=a;auto order=channels(n);
  std::copy(order.begin(),order.end(),w.begin()+2);
  C(ar_channel_map(n,a.data()+2)==order.size());C(a==w);
 }
}
static uint32_t le(const uint8_t*p,unsigned n){uint32_t x=0;for(unsigned i=0;i<n;++i)x|=uint32_t(p[i])<<(8*i);return x;}
static void R400(){
 // Ordinary media format payload from the real playback buffer builder.
 // Examine channel count, sample precision and signedness in memory only.
 for(unsigned bits:{16u,32u})for(unsigned n:{1u,2u,4u,8u})for(unsigned rate:{44100u,48000u,96000u}){
  std::array<uint8_t,512> data;data.fill(0xB7);ArFormat f{rate,uint16_t(bits),uint16_t(n)};
  uint32_t len=ar_config_playback_shmem(data.data(),data.size(),17,23,&f);auto p=data.data();
  C(len>=84&&len<=96);if(len<84||len>data.size())continue;
  C(le(p,4)>>8==len&&le(p+12,4)==AR_IID_PLAY_SHMEM&&le(p+16,4)==23);
  C(le(p+36,4)==len-40&&le(p+48,4)==len-56);
  C(le(p+68,4)==rate&&le(p+72,2)==bits&&le(p+74,2)==1&&le(p+76,2)==bits&&le(p+78,2)==bits-1);
  C(le(p+80,2)==1&&le(p+82,2)==n);
  auto ch=channels(n);for(unsigned i=0;i<ch.size();++i)C(p[84+i]==ch[i]);
  C(p[len]==0xb7);
 }
}
static void R401(){
 // Neutral gray invariant from the true adaptively built color matrix.
 for(unsigned noise=0;noise<=512;++noise){auto m=erhaiIspBuildCcm(noise);C(m.rr+m.rg+m.rb==256);C(m.gr+m.gg+m.gb==256);C(m.br+m.bg+m.bb==256);}
}
static void R402(){
 // Verify all six cross-channel coefficients soften monotonically to 75%
 // at high ISO, integer quarter-step, and clamp beyond declared noise range.
 const auto a=erhaiIspBuildCcm(0),b=erhaiIspBuildCcm(256);
 std::array<int,6> base{a.rg,a.rb,a.gr,a.gb,a.br,a.bg};
 std::array<int,6> high{b.rg,b.rb,b.gr,b.gb,b.br,b.bg};
 for(unsigned i=0;i<6;++i)C(high[i]==base[i]*3/4);
 for(unsigned noise=0;noise<=260;++noise){
  auto m=erhaiIspBuildCcm(noise);std::array<int,6> val{m.rg,m.rb,m.gr,m.gb,m.br,m.bg};
  for(unsigned i=0;i<6;++i){C(val[i]<=high[i]&&val[i]>=base[i]);C(val[i]==base[i]*(256-int(std::min(noise,256u)/4))/256);}
 }
}
static const unsigned phaseChannels[4][4]={{0,1,1,2},{1,0,2,1},{1,2,0,1},{2,1,1,0}};
static void R403(){
 // Independent affine surfaces on the three CFA channels; low-noise
 // bilinear average must recover every source channel at interior pixels.
 for(unsigned bayer=0;bayer<4;++bayer)for(unsigned grad:{0u,1u,8u}){
  std::array<uint16_t,20*18> mosaic;uint32_t offsets[]={60,130,250};
  for(unsigned y=0;y<18;++y)for(unsigned x=0;x<20;++x)mosaic[y*20+x]=offsets[phaseChannels[bayer][(y%2)*2+x%2]]+grad*x+2*grad*y;
  for(unsigned y=1;y<17;++y)for(unsigned x=1;x<19;++x){
   uint32_t r,g,b;erhaiIspSampleRgbBilinear(mosaic.data(),20,x,y,bayer,&r,&g,&b);
   C(r==offsets[0]+grad*x+2*grad*y&&g==offsets[1]+grad*x+2*grad*y&&b==offsets[2]+grad*x+2*grad*y);
  }
 }
}
static void R404(){
 // MHC high-quality demosaic's gradient correction must preserve a
 // neutral affine ramp, with no Bayer-dependent hue on the interior.
 for(unsigned bayer=0;bayer<4;++bayer)for(int dx:{-6,0,6})for(int dy:{-4,0,4}){
  std::array<uint16_t,18*18> a;
  for(int y=0;y<18;++y)for(int x=0;x<18;++x)a[y*18+x]=500+dx*x+dy*y;
  for(unsigned y=2;y<16;++y)for(unsigned x=2;x<16;++x){
   uint32_t r,g,b;erhaiIspSampleRgb(a.data(),18,x,y,bayer,&r,&g,&b);
   C(r==a[y*18+x]&&g==r&&b==r);
  }
 }
}
static const ErhaiIspCcm identityCCM{256,0,0,0,256,0,0,0,256};
static void R405(){
 // Identity matrix and explicit synthetic tone table independently isolate
 // pre-clamp of bright highlights and per-channel AWB multipliers.
 std::array<uint8_t,4096> table;for(unsigned i=0;i<table.size();++i)table[i]=i/16;
 for(unsigned r:{0u,64u,100u,1023u})for(unsigned g:{0u,719u,1023u})for(unsigned b:{1u,512u,1023u})for(unsigned gain:{0u,1024u,4096u,8192u}){
  uint8_t ro,go,bo;erhaiIspShadePixelCcm(r,g,b,gain,1024,gain,&identityCCM,table.data(),&ro,&go,&bo);
  auto ref=[](unsigned x,unsigned k){return std::min(4095u,x*k/1024)/16;};
  C(ro==ref(r,gain)&&go==ref(g,1024)&&bo==ref(b,gain));
 }
}
static std::vector<uint16_t> cfa(unsigned w,unsigned h,unsigned phase,std::array<uint16_t,3> rgb){
 std::vector<uint16_t>a(w*h);for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x)a[y*w+x]=rgb[phaseChannels[phase][(y%2)*2+x%2]];return a;
}
static bool near(float a,float b,float e=1e-4f){return std::abs(a-b)<=e;}
static void R406(){
 // First uncalibrated neutral scene initializes the AWB state consistently,
 // independent of Bayer order (color bias explicitly part of the contract).
 for(unsigned p=0;p<4;++p)for(unsigned brightness:{80u,200u,400u,700u}){
  auto a=cfa(64,48,p,{uint16_t(brightness),uint16_t(brightness),uint16_t(brightness)});
  ErhaiIspAwbState s{9,8,7,0};erhaiIspUpdateAwb(a.data(),64,48,p,64,1,&s);
  C(s.initialized&&near(s.gainR,1.035f)&&near(s.gainB,.965f));C(s.digital>=.85f&&s.digital<=3.f);
 }
}
static void R407(){
 // Independent geometric recurrence for the 0.15 scene-change AWB update.
 auto a=cfa(64,48,0,{170,200,250}),b=cfa(64,48,0,{300,200,180});
 ErhaiIspAwbState before{},after{};erhaiIspUpdateAwb(a.data(),64,48,0,64,1,&before);erhaiIspUpdateAwb(b.data(),64,48,0,64,1,&after);
 auto state=before;for(unsigned i=1;i<=30;++i){
  erhaiIspUpdateAwb(b.data(),64,48,0,64,1,&state);double q=std::pow(.85,double(i));
  C(near(state.gainR,float(after.gainR+(before.gainR-after.gainR)*q)));
  C(near(state.gainB,float(after.gainB+(before.gainB-after.gainB)*q)));
  C(near(state.digital,float(after.digital+(before.digital-after.digital)*q)));
 }
}
static void R408(){
 // Exact high analogue-ISO digital gain cap selection for dim scenes.
 auto a=cfa(64,48,0,{10,10,10});
 for(float gain:{1.f,2.f,7.999f,8.f,32.f,100.f}){
  ErhaiIspAwbState s{};erhaiIspUpdateAwb(a.data(),64,48,0,64,gain,&s);
  C(near(s.digital,gain<8.f?3.f:2.15f));
 }
}
static void R409(){
 // Dense bright scene cannot amplify below the documented 0.85 digital floor.
 for(unsigned p=0;p<4;++p)for(uint16_t br:{400,600,800,959}){
  auto a=cfa(64,48,p,{br,br,br});ErhaiIspAwbState s{};
  erhaiIspUpdateAwb(a.data(),64,48,p,64,2,&s);C(near(s.digital,.85f));
 }
}
static ErhaiIspRenderJob jobFor(const std::vector<uint16_t>& a,const std::array<uint8_t,4096>& lut,
 std::vector<uint8_t>& p,std::vector<uint8_t>& uv,bool yuv,unsigned phase){
 ErhaiIspRenderJob j{};j.lin=a.data();j.lut=lut.data();j.plane0=p.data();j.plane1=yuv?uv.data():nullptr;
 j.stride0=yuv?12:39;j.stride1=12;j.srcW=16;j.srcH=16;j.cropX=2;j.cropY=2;j.cropW=8;j.cropH=8;
 j.dstW=8;j.dstH=8;j.effBayer=phase;j.mulR=j.mulG=j.mulB=1024;j.ccm=identityCCM;j.is420v=yuv;j.useBilinear=1;return j;
}
static void R410(){
 // One requested BGRA block strip, CFA color identity and alpha; all
 // unrequested rows and row-padding retain their sentinel bytes.
 std::array<uint8_t,4096> lut;for(unsigned i=0;i<lut.size();++i)lut[i]=i%256;
 for(unsigned phase=0;phase<4;++phase){
  auto a=cfa(16,16,phase,{35,123,201});std::vector<uint8_t> dest(39*8,0xB7),uv;
  auto j=jobFor(a,lut,dest,uv,false,phase);erhaiIspRenderBlocks(&j,1,3);
  for(unsigned y=0;y<8;++y)for(unsigned x=0;x<39;++x){
   const uint8_t rgba[4]={201,123,35,255};uint8_t want=y>=2&&y<6&&x<32?rgba[x%4]:0xB7;C(dest[y*39+x]==want);
  }
 }
}
static void R411(){
 // BT.709 video range black/white and neutral chroma; compare all padding.
 std::array<uint8_t,4096> lut;for(unsigned i=0;i<lut.size();++i)lut[i]=i%256;
 for(unsigned phase=0;phase<4;++phase)for(uint16_t gray:{0,128,255}){
  auto a=cfa(16,16,phase,{gray,gray,gray});std::vector<uint8_t> y(12*8,0xB7),uv(12*4,0xB7);
  auto j=jobFor(a,lut,y,uv,true,phase);erhaiIspRenderBlocks(&j,0,4);
  unsigned want=gray==0?16:gray==255?235:126;
  for(unsigned i=0;i<y.size();++i)C(y[i]==(i%12<8?want:0xB7));
  for(unsigned i=0;i<uv.size();++i)C(uv[i]==(i%12<8?128:0xB7));
 }
}
static void R412(){
 // 13-sample diamond denoise: independent weighted-coordinate model,
 // compare exact integer value to within one LSB from Q15 reciprocal rounding.
 uint16_t recip[21]{};for(unsigned i=1;i<=20;++i)recip[i]=uint16_t(std::lround(32768.0/i));
 for(int center:{15,80,200})for(int difference:{0,3,17,40})for(int thresh:{0,3,17,40}){
  uint8_t block[5][5];for(int y=0;y<5;++y)for(int x=0;x<5;++x)block[y][x]=uint8_t(std::clamp(center+((x+y)%3-1)*difference,0,255));block[2][2]=center;
  int sum=0,w=0;for(int y=-2;y<=2;++y)for(int x=-2;x<=2;++x){
   int d=std::abs(x)+std::abs(y);if(d>2)continue;int n=block[y+2][x+2];if(std::abs(n-center)>thresh)continue;
   int q=d==0?4:(d==1?2:1);sum+=n*q;w+=q;
  }
  int got=erhaiIspSigmaY5(block[0],block[1],block[2],block[3],block[4],2,thresh,recip);
  C(std::abs(got-int(std::lround(double(sum)/w)))<=1);C(got>=std::max(0,center-thresh)&&got<=std::min(255,center+thresh));
 }
}
using namespace sm8750video;
static void R413(){
 // Encoder uses configured cadence and peak input size, not the decoder's
 // rolling sample window. Tiny or later frames don't reduce the demand.
 for(unsigned fps:{24u,30u,60u,120u}){vload::Demand d;d.fps=fps;d.mbpf=8160;
  for(unsigned i=0;i<1000;++i){unsigned bytes=(i*37)%5000;d.queued(uint64_t(i)*50000,bytes);
   C(d.fps==fps&&!d.counted&&!d.measured&&d.windowUs==0);C(d.maxInput>=bytes);
  }
  unsigned expected=0;for(unsigned i=0;i<1000;++i)expected=std::max(expected,(i*37)%5000);
  C(d.maxInput==expected&&d.admittedMbps()==uint64_t(fps)*8160);
 }
}
static void R414(){
 // Decoder rate measurement opens fresh windows and clamps dense pulses to
 // 480 fps, then sparse later inputs to 30; max byte count persists.
 vload::Demand d;d.decoder=true;d.fps=480;
 for(unsigned i=0;i<600;++i)d.queued(i*1000,i);
 C(!d.measured&&d.counted==600);
 d.queued(1000000,4096);C(d.measured&&d.fps==480&&!d.counted&&d.maxInput==4096);
 d.queued(3000000,9);d.queued(3999999,10);C(d.counted==2&&d.fps==480);
 d.queued(4000000,10);C(d.measured&&d.fps==30&&!d.counted&&d.maxInput==4096);
}
static void R415(){
 // For large input bandwidth and tiny pixel counts, VSP dominates; stage-1
 // demand is three times stage-2, independently derived from documented formula.
 for(unsigned fps:{24u,60u,120u})for(unsigned size:{1000000u,2000000u,3000000u}){
  vload::Demand d;d.fps=fps;d.mbpf=300;d.maxInput=size;d.stage=2;
  uint64_t vsp=uint64_t(fps)*uint64_t(size)*4*21/20;C(d.cycles()==vsp);
  d.stage=1;C(d.cycles()==3*vsp);
 }
}
static void R416(){
 // Non-LIFO remove compaction maintains identity and sum; removing an absent
 // demand after a normal removal has no additional effect.
 vload::Demand a[5];vload::Budget b;uint64_t sum=0;
 for(unsigned i=0;i<5;++i){a[i].fps=20+5*i;a[i].mbpf=2500*(i+1);C(b.add(a+i));sum+=a[i].cycles();}
 C(b.count==5&&b.cycles()==sum);
 for(unsigned i:{2u,0u,3u,4u,1u}){b.remove(a+i);sum-=a[i].cycles();C(b.cycles()==sum);unsigned before=b.count;
  b.remove(a+i);C(b.count==before&&b.cycles()==sum);
  for(unsigned j=0;j<b.count;++j)C(b.sessions[j]!=a+i);
  C(!b.sessions[b.count]);
 }
}
static void R417(){
 // Explicit session ID namespace exhaustion near the final two IDs: no
 // wrap/reuse of previously closed logical identifiers.
 vload::Sessions s;s.serial=0xfffd;uint32_t first=0,last=0,beyond=777;
 C(s.acquire(&first)==0&&first==0x5636fffeu);C(s.closing(first,false)==0);s.closed(first,false);
 C(s.acquire(&last)==0&&last==0x5636ffffu);C(s.closing(last,false)==0);s.closed(last,false);
 C(s.acquire(&beyond)==-16&&beyond==777&&s.serial==0xffff);
}
static void R418(){
 // Poisoned slots remain unavailable while healthy slots can be reused in
 // successive epochs; close operations must target the matching phase/owner.
 vload::Sessions s;uint32_t badID=0,healthy=0;C(s.acquire(&badID)==0&&s.start(badID));
 C(s.closing(badID,true)==-16&&s.index(badID)==0);
 s.closed(badID,true);C(s.index(badID)==0); // no closing claim yet
 C(s.closing(badID,false)==0);s.closed(badID,true);
 for(unsigned n=0;n<80;++n){C(s.acquire(&healthy)==0&&healthy!=badID&&s.index(healthy)==1);
  C(s.closing(healthy,false)==0);s.closed(healthy,false);
  C(s.entries[0].phase==vload::Sessions::Poisoned&&s.entries[0].id==badID);}
}
static void R419(){
 // Synchronous successful completion: ACK must follow emission, and the
 // original reply is owned exactly once independently of callback count.
 for(uint64_t token:{1ull,7000ull,0xabcdefull}){
  stream::Completion c;c.begin(0,token,500);
  C(c.synchronous&&c.request==token&&!c.ack()&&!c.claimReply(true,500));
  C(c.claimEmit()&&!c.claimEmit());c.sent(true);C(!c.claimReply(true,501));C(c.ack()&&!c.ack());
  C(c.claimReply(true,502)==token&&!c.claimReply(true,503)&&!c.claimEmit());
 }
}
static void R420(){
 // Exact synchronous deadline: after ACK, success is possible one tick
 // before expiry but not at expiry. Error still releases request exactly once.
 for(uint64_t t:{0ull,1000ull,1000000ull})for(unsigned delta:{7999u,8000u,8001u}){
  stream::Completion c;c.begin(0,22,t);C(c.claimEmit());c.sent(true);C(c.ack());
  C(c.expired(t+delta)==(delta>=8000));uint64_t success=c.claimReply(true,t+delta);
  C(success==(delta<8000?22u:0u));C(c.claimReply(false,t+delta)==(delta<8000?0u:22u));
  C(!c.claimReply(false,t+delta)&&!c.expired(t+delta));
 }
}
static void R421(){
 // Failed emission cannot be converted to successful ACK/reply; the
 // synchronous error path retains single ownership of the caller response.
 for(uint64_t token:{2ull,555ull,888888ull}){
  stream::Completion c;c.begin(0,token,0);C(c.claimEmit());c.sent(false);
  C(c.failed&&!c.emitSent&&!c.ack()&&!c.claimEmit());C(!c.claimReply(true,1));
  C(c.claimReply(false,1)==token&&!c.claimReply(false,2));
 }
}
static void R422(){
 // Held async reply planner: normal decoder failure admits deferred request
 // only when admission reply was actually sent; invalidating always suppresses.
 for(bool inv:{false,true})for(bool sent:{false,true})for(int err:{-12911,-1,-50}){
  stream::Record r;r.phase=stream::Phase::Admitting;
  auto p=stream::heldCleanupPlan(inv,err);C(p.admit==!inv&&p.error==(inv?err:0)&&p.info==(inv?0u:1u));
  stream::completeHeldReply(r,p,sent);
  C(r.phase==(!inv&&sent?stream::Phase::Admitting:stream::Phase::Emitted));
 }
}
static void R423(){
 // Tile callbacks are mandatory once for all accepted non-free records,
 // including invalidating exit; a Free slot owns no callback.
 for(auto phase:{stream::Phase::Free,stream::Phase::Admitting,stream::Phase::Submitted,stream::Phase::Picture,stream::Phase::Emitted})for(bool inv:{false,true}){
  stream::Record r;r.phase=phase;r.completion.begin(1,3,0);
  C(stream::exitEmit(r,true,inv)==(phase!=stream::Phase::Free));C(!stream::exitEmit(r,true,inv));
 }
}
static void R424(){
 // A freed early array slot gets a newer serial: older held admissions
 // fence a later sync queue even after array-slot reuse.
 stream::Ledger l;
 C(l.accept(1,1,true)&&l.accept(2,1,false)&&l.accept(3,0,false));
 C(l.nextQueued()&&l.nextQueued()->token==1);C(l.retire(1));
 C(l.accept(4,0,false)&&l.nextAdmission()->token==2&&!l.nextQueued());
 C(l.publish(2)&&l.nextQueued()->token==2&&l.retire(2));
 C(l.nextQueued()->token==3&&l.retire(3)&&l.nextQueued()->token==4);
}
static void R425(){
 // Input ownership fairness chooses least-used free slot. Receipts are
 // attributed to exact token and return ownership without changing uses.
 stream::Ledger l;
 for(uint64_t n=1;n<=88;++n){
  C(l.accept(n));int want=n%2?0:1,slot=l.freeInput();C(slot==want);
  C(l.submit(n,unsigned(slot)));uint64_t t=0;C(l.ebd(unsigned(slot),&t)&&t==n);C(l.retire(n));C(l.inputsEmpty());
 }
 C(l.inputUses[0]==44&&l.inputUses[1]==44&&l.inputReuse==86);
}
static void R426(){
 // No-display picture has the same completed logical record but never a
 // loaned output plane; subsequent visible frame can use that Raw slot.
 for(unsigned slot:{0u,4u,63u}){
  stream::Ledger l;C(l.accept(1)&&l.submit(1,0)&&l.pictureNoOutput(1));
  C(l.loansEmpty()&&!l.release(slot,1));C(l.ebd(0)&&l.retire(1));
  C(l.accept(2)&&l.submit(2,0)&&l.picture(2,slot)&&!l.loansEmpty());
  C(l.rawUses[slot]==1&&l.release(slot,2)&&l.loansEmpty());
 }
}
static void R427(){
 // Host-only pure Layout allocator. Independent 16KiB interval arithmetic
 // verifies packing, capacity, 4KiB page membership and intervening gaps.
 session::Layout l;l.general=true;
 uint64_t off=0;unsigned index=0;
 for(unsigned size:{1u,4096u,4097u,16384u,16385u,65536u}) {
  C(l.add(session::Raw,index,size,2));auto*b=l.find(session::Raw,index);
  C(b&&b->off==off&&b->size==size&&b->capacity==size);
  uint64_t pages=(size+4095u)/4096;uint64_t span=(size+16383u)/16384*16384;
  for(unsigned p=0;p<(span+16384)/4096;++p)C(l.mapped(unsigned(off/4096)+p)==(p<pages));
  off+=span+16384;C(l.bytes==off);++index;
 }
 C(!l.find(session::Raw,index));
}
static void R428(){
 // Real active-row traversal must exclude every stride padding byte and
 // the luma/chroma gap; callback receives 240+120 rows of 320 bytes.
 std::vector<uint8_t> a(session::kRawBytes,0xb7);unsigned expectedRows=360;
 for(unsigned plane=0;plane<2;++plane)for(unsigned y=0;y<(plane?120u:240u);++y)for(unsigned x=0;x<320;++x)
  a[(plane?session::kUvOffset:0)+y*384+x]=uint8_t((7*x+13*y+23*plane)%251);
 unsigned n=0;session::activeRows(a.data(),[&](const uint8_t*data,unsigned bytes){
  C(bytes==320&&n<360);unsigned plane=n<240?0:1,y=n<240?n:n-240;
  for(unsigned x=0;x<bytes;++x)C(data[x]==uint8_t((7*x+13*y+23*plane)%251));++n;
 });
 C(n==expectedRows);
}
static void R429(){
 // Visible dimensions are even, >=96 and under both global and codec
 // macroblock limits; coded rectangle may include odd crop edge dimensions.
 for(const auto& c:caps::kCodecs)for(unsigned w:{95u,96u,97u,1920u,4096u,4097u,8192u})for(unsigned h:{95u,96u,97u,1080u,2176u,4352u,8192u}){
  uint64_t blocks=uint64_t((w+15)/16)*((h+15)/16);
  const bool core=w<=8192&&h<=8192&&blocks<=139264;
  bool specific=w<=c.maxWidth&&h<=c.maxHeight&&blocks<=c.maxMbpf;
  C(caps::codedDimensionsSupported(c,w,h)==(core&&specific));
  C(caps::dimensionsSupported(c,w,h)==(core&&specific&&w>=96&&h>=96&&w%2==0&&h%2==0));
 }
}
static void R430(){
 // Four published codec identities round-trip through IDs and FourCCs;
 // declared pixel container bit depth is not interchangeably accepted.
 const char* names[]={"avc","hevc","vp9","av1"};uint32_t four[]={tag("avc1"),tag("hvc1"),tag("vp09"),tag("av01")};
 for(unsigned i=0;i<4;++i){
  auto id=static_cast<caps::CodecId>(i+1);auto*c=caps::findById(id);C(c&&c==caps::findByFourcc(four[i]));
  if(c){C(std::strcmp(c->shortName,names[i])==0);for(unsigned depth:{8u,9u,10u,12u})C(caps::is10BitPixelFormatSupported(id,depth)==(depth==8||(depth==10&&i!=0)));}
 }
 C(!caps::findByFourcc(tag("jpeg"))&&!caps::findByFourcc(tag("av01")+1));
}
int main(int argc,char**argv){
 if(argc!=2)return 3;id=unsigned(std::strtoul(argv[1],nullptr,10));
 switch(id){
#define RUN(n) case n:R##n();break
 RUN(391);RUN(392);RUN(393);RUN(394);RUN(395);RUN(396);RUN(397);RUN(398);RUN(399);RUN(400);
 RUN(401);RUN(402);RUN(403);RUN(404);RUN(405);RUN(406);RUN(407);RUN(408);RUN(409);RUN(410);
 RUN(411);RUN(412);RUN(413);RUN(414);RUN(415);RUN(416);RUN(417);RUN(418);RUN(419);RUN(420);
 RUN(421);RUN(422);RUN(423);RUN(424);RUN(425);RUN(426);RUN(427);RUN(428);RUN(429);RUN(430);
#undef RUN
 default:return 3;
 }
 std::printf("{\"round\":%u,\"checks\":%u,\"mismatches\":%u}\n",id,checks,bad);
 return bad?2:0;
}
