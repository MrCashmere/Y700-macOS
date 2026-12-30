// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Portable FC panel and display state; all addresses used are abstract fixture values.
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>
#include "DpuPcc.h"
#include "DpuScale.h"
#include "DpuCursor.h"
#include "DpuCadence.h"
#include "SleepScanout.h"
using namespace sm8750dpu;
static unsigned long long checks=0,bad=0;
#define CHECK(q) do{++checks;if(!(q)){if(bad<5)std::fprintf(stderr,"behavior mismatch at %d\n",__LINE__);++bad;}}while(false)

static void r41(){
 // Legacy sign-magnitude acceptance is an explicit policy; normal Night Shift uses 2's complement.
 using namespace pcc;
 for(unsigned k=0;k<9;k++)for(uint64_t mag:{0ull,1ull,32767ull,32768ull,32769ull,1ull<<32,4ull<<32}){
  uint64_t raw[9]={};int32_t expected=int32_t(std::llround(static_cast<long double>(mag)/65536.L));
  raw[k]=mag;auto pos=decodeS3132(raw,false);CHECK(pos.ok&&pos.m.m[k/3][k%3]==expected);
  if(mag){
   raw[k]=0-mag;auto neg=decodeS3132(raw,false);CHECK(neg.ok&&neg.m.m[k/3][k%3]==-expected&&neg.negativeTwos==1);
   raw[k]=(1ull<<63)|mag;auto alt=decodeS3132(raw,true);CHECK(alt.ok&&alt.m.m[k/3][k%3]==-expected&&alt.negativeSignMagnitude==1);
   auto refuse=decodeS3132(raw,false);CHECK(!refuse.ok);
  }
 }
}
static void r42(){
 // Use exact wider-integer dot products and independent symmetric nearest rounding to avoid reproducing the code's decomposition.
 using namespace pcc;uint32_t rng=0x55667788;
 for(unsigned round=0;round<3600;++round){
  auto next=[&]{rng=rng*1664525u+1013904223u;return int32_t(rng%524289)-262144;};
  Matrix a{},b{};for(auto &r:a.m)for(auto &q:r)q=next();for(auto &r:b.m)for(auto &q:r)q=next();
  if(round%3==0){a={};b={};a.m[1][0]=round%2?1:-1;b.m[0][2]=kOne/2;}
  for(int32_t limit:{kOne,4*kOne,8*kOne}){
   auto got=multiply(a,b,limit);
   for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j){
    int64_t num=0;for(unsigned k=0;k<3;++k)num+=int64_t(a.m[i][k])*b.m[k][j];
    const auto val=std::llround(static_cast<long double>(num)/65536.L);
    CHECK(got.m[i][j]==std::clamp<long long>(val,-limit,limit));
   }
  }
 }
}
static void r43(){
 // Exactly scaled ramps, each possible reference channel, then two different shapes and all-zero.
 using namespace pcc;
 for(unsigned reference=0;reference<3;++reference)for(unsigned shape=1;shape<=3;++shape)for(unsigned gain:{0u,1u,2u,3u}){
  std::array<uint32_t,kGammaWords> raw{};
  unsigned scales[3]={gain,2,1};scales[reference]=4;
  for(unsigned c=0;c<3;c++)for(unsigned i=0;i<256;i++){
   unsigned step=i;if(shape>1)step=i*i;if(shape>2)step*=i;
   raw[c*257+1+i]=step*scales[c];
  }
  auto result=fitGamma(raw.data(),raw.size());CHECK(result.ok&&result.reference==reference&&result.worstMilli==0);
  for(unsigned c=0;c<3;++c)CHECK(result.m.m[c][c]==int32_t(scales[c]*16384));
  for(unsigned c=0;c<3;++c)for(unsigned j=0;j<3;++j)if(c!=j)CHECK(result.m.m[c][j]==0);
 }
 std::array<uint32_t,kGammaWords> raw{};CHECK(!fitGamma(raw.data(),raw.size()).ok);
 for(unsigned i=0;i<256;i++){raw[1+i]=i*255;raw[258+i]=i*i;raw[515+i]=i*255;}
 CHECK(!fitGamma(raw.data(),raw.size()).ok);
 raw[258+128]=0;CHECK(!fitGamma(raw.data(),raw.size()).ok);
}
static void r44(){
 using namespace pcc;
 // Boundary and every small signed half-step: PCC S3.15 sign and saturation independent of the fixed-matrix input parser.
 std::vector<int32_t> vals{-6*kOne,-4*kOne-2,-4*kOne-1,-4*kOne,-4*kOne+1,4*kOne-3,4*kOne-2,4*kOne-1,4*kOne,4*kOne+1,6*kOne};
 for(int v=-1024;v<=1024;v++)vals.push_back(v);
 for(bool allow:{false,true})for(auto v:vals){
  Matrix m{};m.m[0][1]=v;const auto words=pccWords(m,allow);
  int64_t nearest=std::llround((!allow&&v<0?0.L:static_cast<long double>(v))/2.L);
  CHECK(words.clampedNegative==unsigned(!allow&&v<0));
  CHECK(words.saturated==unsigned(nearest < -131072||nearest>131071));
  int32_t want=int32_t(std::clamp<int64_t>(nearest,-131072,131071));
  uint32_t code=want<0?uint32_t(262144+want):uint32_t(want);
  CHECK(words.w[0][1]==code);
  for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j)if(i!=0||j!=1)CHECK(words.w[i][j]==0);
 }
}
static void r45(){
 using namespace scale;
 const int64_t unit=2097152;
 for(unsigned source:{952u,953u,1200u,1524u,1800u,1903u,1904u})for(unsigned split:{1u,17u,317u,951u,952u,953u,1400u,1887u,1903u}){
  unsigned panel=1904;Axis l{},r{};
  const unsigned owner=source*split/panel;
  bool expected=owner>0&&owner<source;
  bool a=axis(source,panel,0,split,5,l),b=axis(source,panel,split,panel-split,5,r);
  CHECK((a&&b)==expected);
  if(!(a&&b))continue;
  CHECK(l.first==0&&l.count==owner&&r.first==owner&&l.count+r.count==source);
  const int64_t step=source*unit/panel;
  CHECK(l.step==step&&r.step==step);
  CHECK(l.first>=l.leftFtch&&r.first>=r.leftFtch);
  CHECK(l.first+l.count+l.rightFtch<=source&&r.first+r.count+r.rightFtch<=source);
  CHECK(l.req==l.count+l.leftFtch+l.rightFtch&&r.req==r.count+r.leftFtch+r.rightFtch);
  // Reconstruct global sample phase from ROI, fetch and preload; floor negative half-step independently.
  auto decode=[&](const Axis &z){return int64_t(z.first)*unit+(int64_t(z.preload)-z.leftFtch-7)*unit+z.phase;};
  const int64_t origin=static_cast<int64_t>(std::floor(static_cast<long double>(step-unit)/2))+16384;
  CHECK(decode(l)==origin);CHECK(decode(r)==origin+step*split);
 }
}
static void r46(){
 using namespace scale;
 // The documented thresholds are exact rational multiples and depend on the larger axis only.
 const uint64_t unit=2097152;
 const uint64_t edges[]={unit+1,unit*5/4,unit*3/2,unit*7/4,unit*2,unit*5/2,unit*3,unit*7/2,unit*4};
 std::vector<uint32_t> steps{1,1048576,2097152,8388608,16777215};
 for(auto e:edges)for(int d:{-1,0,1})steps.push_back(uint32_t(e+d));
 for(auto x:steps)for(auto y:steps){
  const unsigned expect=unsigned(std::upper_bound(std::begin(edges),std::end(edges),std::max(x,y))-std::begin(edges));
  CHECK(lutRow(x,y)==expect);CHECK(lutRow(y,x)==expect);
 }
}
static void r47(){
 // FC generation intentionally keeps one DMA4 cursor plane across the whole 1904-wide panel (panel.py kHalfWidth rewrite).
 // Independently enumerate every visible pixel; desktop seam crossing must neither duplicate nor clip the cursor.
 for(int x:{-70,-31,-15,0,920,932,941,952,960,1880,1903,1904})for(int y:{-36,-13,0,1500,3010,3039,3040})
 for(int gx:{0,7,12})for(int gy:{0,5}){
  const int w=32,h=23;auto out=cursor::plan(0x11000000,256,64,64,x,y,gx,gy,w,h,false);
  unsigned counts[2]={};
  for(int j=0;j<h;++j)for(int i=0;i<w;++i){
   int px=x+gx+i,py=y+gy+j;if(px<0||px>=1904||py<0||py>=3040)continue;
   const unsigned half=0;const auto &r=out.half[half];++counts[half];
   CHECK(r.active&&px>=r.outX&&px<int(r.outX+r.w)&&py>=r.outY&&py<int(r.outY+r.h));
   CHECK(int(r.srcX)+px-r.outX==gx+i&&int(r.srcY)+py-r.outY==gy+j);
  }
  for(unsigned i=0;i<2;i++)CHECK(counts[i]==unsigned(out.half[i].w)*out.half[i].h&&out.half[i].active==(counts[i]!=0));
  CHECK(out.visible()==bool(counts[0]||counts[1])&&!out.dirtyPixels);
 }
}
static void r48(){
 // Four activity patterns and dirty redraw/no dirty (movement vs stage changes); compare per-half required bit sets.
 using namespace cursor;
 int pxs[]={-50,20,940,1100,1880,1904};
 for(bool prevValid:{false,true})for(int a:pxs)for(int b:pxs)for(bool dirty:{false,true})for(bool changedAddr:{false,true}){
  auto prev=plan(0x11000000,256,64,64,a,10,0,0,32,20,false);
  auto next=plan(changedAddr?0x11010000:0x11000000,256,64,64,b,10,0,0,32,20,dirty);
  unsigned want=0;for(unsigned i=0;i<2;i++){
   if(!prevValid||prev.half[i].active!=next.half[i].active){want|=kStageFlush[i];continue;}
   if(next.half[i].active && (a!=b||dirty||changedAddr))want|=kFlushBit[i];
  }
  CHECK(flushMask(prev,prevValid,next)==want);
 }
}
static void r49(){
 // Sorted raw timestamps give independent upper-percentile bucket endpoints and exact published band counts.
 for(unsigned offset:{0u,1u,177u,250u}){
  Hist h{};std::vector<uint64_t> v;
  for(unsigned z=0;z<=200;z++){auto us=uint64_t(z)*250+offset;h.add(us);v.push_back(us);}
  for(uint64_t us:{35000u,35001u,50000u,50001u,99999u}){h.add(us);v.push_back(us);}
  std::sort(v.begin(),v.end());CHECK(h.n==v.size()&&h.maxUs==v.back());
  uint64_t sum=0;for(auto us:v)sum+=us;CHECK(h.sumUs==sum);
  for(unsigned p:{0u,1u,100u,250u,500u,900u,990u,999u,1000u,5000u}){
   auto rank=std::max<size_t>(1,(v.size()*std::min(p,1000u)+999)/1000);
   auto us=v[rank-1];auto endpoint=us>50000?v.back():std::max<uint64_t>(250,((us+249)/250)*250);
   CHECK(h.pct(p)==endpoint);
  }
  uint64_t out[6]={},expected[6]={};h.bands(out);
  uint64_t edges[]={9500,12500,18000,26000,35000};
  for(auto us:v)expected[std::lower_bound(std::begin(edges),std::end(edges),us)-std::begin(edges)]++;
  for(unsigned i=0;i<6;i++)CHECK(out[i]==expected[i]);
  h.clear();CHECK(!h.n&&!h.sumUs&&!h.maxUs&&!h.pct(999));
 }
}
static void r50(){
 using namespace sleep_scanout;
 // Synthetic observable counters: report a delta across ordinary U32 rollover and use elapsed monotonic time, or requested windows.
 for(unsigned frames:{12u,18u,24u,33u})for(uint32_t start:{0u,UINT32_MAX-10,UINT32_MAX})for(uint64_t elapsed:{0ull,190100ull,200000ull,209400ull}){
  unsigned reads=0,sleeps=0,times=0,gates=0;
  auto rd=[&](uint32_t off){++reads;unsigned i=off>=sleep_scanout::kIntfStride;off%=sleep_scanout::kIntfStride;return off==kIntfFrames?uint32_t(start+i+(sleeps?frames+i:0)):1u;};
  auto slept=[&](unsigned ms){CHECK(ms==200);++sleeps;};
  auto now=[&]{return uint64_t(12340000)+(times++?elapsed:0);};
  auto gate=[&](const char **why){++gates;*why="open";return true;};
  auto m=measureRateGate(rd,slept,now,gate,200);
  CHECK(!m.busDead&&!m.clockClosed&&reads==16&&sleeps==1&&gates==2);
  const uint64_t dt=elapsed?elapsed:200000;
  CHECK(m.elapsedUs==dt);
  for(unsigned i=0;i<2;i++){CHECK(m.intf[i].df==frames+i);CHECK(m.intf[i].hz==std::llround((frames+i)*1000000.L/dt));}
 }
 for(bool initial:{false,true}){
  unsigned reads=0,sleeps=0,gates=0;
  auto m=measureRateGate([&](uint32_t){++reads;return 1u;},[&](unsigned){++sleeps;},[]{return uint64_t(1);},[&](const char **why){*why="closed";return ++gates==1&&initial;});
  CHECK(m.clockClosed&&reads==(initial?8u:0u)&&sleeps==unsigned(initial)&&gates==(initial?2u:1u));
 }
}

int main(int argc,char**argv){
 if(argc!=2)return 3;
 const int n=std::atoi(argv[1]);switch(n){
 case 41:r41();break;case 42:r42();break;case 43:r43();break;case 44:r44();break;case 45:r45();break;case 46:r46();break;case 47:r47();break;case 48:r48();break;case 49:r49();break;case 50:r50();break;default:return 3;}
 std::printf("{\"checks\":%llu,\"mismatches\":%llu}\n",checks,bad);return bad?2:0;
}
