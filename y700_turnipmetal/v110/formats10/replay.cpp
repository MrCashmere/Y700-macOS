// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Real extracted FC register clauses and methods run on memory-only stand-ins.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <array>
#include <cstring>
#include <vector>
#include "Contract.h"
#include "Layout.h"
using experiment::Depth;
using experiment::Identity;
using experiment::Claim;
using experiment::Producer;
using VkFormat=uint32_t;using MTLPixelFormat=uint32_t;using IOSurfaceRef=uint32_t;
enum :uint32_t {VK_FORMAT_B8G8R8A8_UNORM=1,VK_FORMAT_B8G8R8A8_SRGB,VK_FORMAT_A2R10G10B10_UNORM_PACK32,VK_FORMAT_A2B10G10R10_UNORM_PACK32,MTLPixelFormatBGRA8Unorm=71};
uint32_t IOSurfaceGetPixelFormat(IOSurfaceRef f){return f;}
#include "producer.inc"
using NSUInteger=size_t;
#include "rows.inc"
constexpr uint32_t kSplash=0x200000,kSplashStride=7616,kPanelWidth=1904,kPanelHeight=3040;
constexpr uint32_t kMdss=0x100,kMdp=0x1000;
constexpr uint32_t kSrc0Addr=0x14,kSrc1Addr=0x18,kSrc2Addr=0x1c,kYStride0=0x24,kYStride1=0x28,kSrcFormat=0x30,kSrcFormatRec1=0x40,
  kUnpack=0x34,kSrcXy=0x08,kOpMode=0x38,kUbwcError=0x138,kMultirect=0x170,kFormatAlphaEnable=0x100;
constexpr uint32_t kFormatBgra=0x236ff,kFormat565=0x23216,kOpModePeOverride=0x80000000,kUnpack565=0x00020001,kUnpackBgra=0x03020001;
struct Pipe {uint32_t base;};
constexpr Pipe kPipes[]={{0x1000},{0x2000}};
struct Registers{
  std::array<uint32_t,4096> words{};
  uint32_t last=0;
  uint32_t rd(uint64_t pa)const{return words.at(pa/4);}
  void wr(uint64_t pa,uint32_t v){words.at(pa/4)=v;last=pa;}
  void note(const char*,...){}
};
namespace ubwc {
constexpr uint32_t kFormatFrameMask=3u<<30,kFormatFrameUbwc=2u<<30;
#include "dx.inc"
struct Word{uint32_t offset,value;};
constexpr Word kMdssWords[]={{0x144,4},{0x150,4},{0x154,1}};
constexpr Word kPipeWords[]={{kUnpack,0x03010002},{0x44,0xc0000000},{0x48,0x87u},{0x134,0xf},{0x74,0x44556677},{0x78,0x00112233}};
constexpr unsigned kPipeWordCount=sizeof(kPipeWords)/sizeof(kPipeWords[0]);
constexpr uint32_t kOpModeDecompress=1,kErrorClear=1u<<31;
}
namespace ub=ubwc;
struct PipeState{
  unsigned pipe=0;bool multirect=false;
  uint32_t offset[2]={0,0},format[2]={kFormatBgra,0},ystride0=0;
};
struct Path{
  PipeState pipe[2]{};
  unsigned count=2;uint32_t flushMask=3;bool alpha=false;
  Path(){pipe[1].pipe=1;}
};
struct PlainRows{
  uint32_t word[ubwc::kPipeWordCount]{},opMode=0,flagsAddress=0,flagsStride=0;
  void restore(Registers &h,uint64_t b)const{
    for(unsigned i=0;i<ubwc::kPipeWordCount;++i)h.wr(b+ubwc::kPipeWords[i].offset,word[i]);
    h.wr(b+kOpMode,opMode);h.wr(b+kSrc2Addr,flagsAddress);h.wr(b+kYStride1,flagsStride);
  }
};
namespace scale{
constexpr unsigned kSepLuts=0,kLutCtrl=4;constexpr uint32_t kPixelExtension=1u<<31;
unsigned program(Registers&,uint64_t,unsigned&,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t){return 1;}
void restore(Registers&,uint64_t,unsigned&){}
}
namespace panelScale{
template<class F>bool matches(F,uint32_t,uint32_t){return true;}
}
#define PANEL_FIELDS \
    Registers hw;Path path;PlainRows plainRows[2]{};unsigned scaling[2]{}; \
    Target current{},programmed{};bool unlatched=false,programmedValid=false,scalePending=false,scaleReady=true,ubwcReady=true;uint32_t pendingFlushMask=0; \
    bool nativeGeometry(unsigned){return true;}
namespace before {
#include "target-old.inc"
struct Panel {
PANEL_FIELDS
#include "panel-old.inc"
};
}
namespace paired {
#include "target-new.inc"
struct Panel {
PANEL_FIELDS
#include "panel-new.inc"
};
}
#undef PANEL_FIELDS
struct Request{bool tiled=false;Depth samples=Depth::unknown;Identity identity{};};
struct Scan{
  uint32_t pending=0;
  bool tiled=false,nextTiled=false;
  Depth samples=Depth::rows8,nextSamples=Depth::unknown;
  Identity identity{};
};
struct Timing {
  bool pack=false;uint32_t width=1904,height=3040;bool packed()const{return pack;}uint32_t stride()const{return pack?4096:8192;}uint32_t laneWidth()const{return width/2;}
};
struct DpBase{
  Registers hw;Scan gScan;Timing gTiming;
  void mmioWr(uint32_t p,uint32_t v){hw.wr(p,v);}
  uint32_t mmioRd(uint32_t p)const{return hw.rd(p);}
  void seed(){programDma0(gTiming,0x100);programDma0(gTiming,0x200);}
  void programDma0(Timing,uint32_t dma){
    hw.wr(dma+kSrc2Addr,0);hw.wr(dma+kYStride1,0);hw.wr(dma+kOpMode,0);
    hw.wr(dma+kSrcFormat,gTiming.packed()?kFormat565:kFormatBgra);
    hw.wr(dma+kUnpack,gTiming.packed()?kUnpack565:kUnpackBgra);hw.wr(dma+kSrcXy,(dma==0x200)?gTiming.laneWidth():0);
  }
};
struct DpOld:DpBase{
#include "dma-old.inc"
};
struct DpNew:DpBase{
#include "dma-new.inc"
};
static uint64_t checks=0,oldFormatMistakes=0,oldStateMistakes=0,newFormatMistakes=0,newStateMistakes=0,rejects=0,colour=0,transitions=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"format10 replay line %d failed\n",__LINE__);std::abort();}}while(0)
constexpr uint32_t expected(uint32_t plain,Depth d){
    if(d==Depth::rows8)return plain;
    return plain|(2u<<30)|(d==Depth::ubwc10?1u<<14:0);
}
template<class Target> Target makeTarget(Depth s,const y700frame::Image &g){
    Target t{};
    t.surface=true;t.base=0x10000+uint32_t(g.flagsBytes);t.stride=7680;
    t.flags=g.tiled()?0x10000:0;t.flagsStride=g.flagsPitch;t.samples=s;
    return t;
}
bool matchesDP(DpBase &dp,uint32_t expectedWord){
    return dp.hw.rd(0x100+kSrcFormat)==expectedWord&&dp.hw.rd(0x200+kSrcFormat)==expectedWord;
}
int main(){
    using experiment::admitted;
    const uint32_t format='&BGA';
    CHECK(old::isOwnFormat(VK_FORMAT_B8G8R8A8_UNORM,format));
    CHECK(!old::isOwnFormat(newer::tenBitFormat,format));
    CHECK(newer::isTenBit(MTLPixelFormatBGRA8Unorm,format));
    CHECK(!newer::isTenBit(72,format));CHECK(!newer::isTenBit(MTLPixelFormatBGRA8Unorm,'BGRA'));
    CHECK(newer::isOwnFormat(newer::tenBitFormat,format));CHECK(!newer::isOwnFormat(VK_FORMAT_B8G8R8A8_UNORM,format));
    for(unsigned v=0;v<256;++v)for(unsigned a=0;a<256;++a)for(unsigned ch:{0u,8u,16u}){
        uint32_t texel=(a<<24)|(v<<ch),code=newer::tenBit(texel);
        unsigned alpha=(a*3+127)/255,channel=(v*1023+127)/255;
        unsigned shift=ch==0?20:ch==8?10:0;
        CHECK(code==(alpha<<30|channel<<shift));
        CHECK(newer::eightBit(code)==(alpha*85u<<24 | v<<ch));colour+=2;
    }
    for(unsigned x=0;x<1024;++x)for(unsigned shift:{0u,10u,20u})for(unsigned alpha=0;alpha<4;++alpha){
        uint32_t c=alpha<<30|x<<shift;
        unsigned rgb=(x*255+511)/1023, dest=shift==0?16:shift==10?8:0;
        CHECK(newer::eightBit(c)==((alpha*85u)<<24 | rgb<<dest));++colour;
    }
    uint64_t paddingChecks=0;
    for(size_t width:{1u,7u,64u})for(size_t rows:{1u,2u,9u})for(size_t pad:{0u,4u,19u}){
        size_t stride=width*4+pad;
        std::vector<char> buf(stride*rows,char(0x5a)), result(stride*rows,char(0xa5));
        std::vector<uint32_t> texels(width*rows);
        for(size_t y=0;y<rows;++y)for(size_t x=0;x<width;++x){
            const uint32_t v=0xff000000u|uint32_t(x*37+y*999);
            std::memcpy(buf.data()+y*stride+x*4,&v,4);
        }
        newer::copyRows(buf.data(),stride,width,rows,true,texels);
        newer::copyRows(result.data(),stride,width,rows,false,texels);
        for(size_t y=0;y<rows;++y){
            CHECK(!std::memcmp(buf.data()+y*stride,result.data()+y*stride,width*4));++paddingChecks;
            for(size_t i=width*4;i<stride;++i){CHECK(uint8_t(result[y*stride+i])==0xa5);++paddingChecks;}
        }
    }
    const Identity key{11,19},other{11,20},wrong{12,19};
    for(Identity expectedId:{Identity{},key})for(Identity claimed:{Identity{},key,other,wrong})
      for(Producer producer:{Producer::absent,Producer::source101,Producer::source110})
       for(Depth samples:{Depth::unknown,Depth::rows8,Depth::ubwc8,Depth::ubwc10})for(bool tiled:{false,true}){
        Claim claim{claimed,producer,samples};
        bool want=expectedId.valid()&&claimed==expectedId&&producer!=Producer::absent&&
            (tiled ? samples==(producer==Producer::source101?Depth::ubwc8:Depth::ubwc10) : samples==Depth::rows8);
        CHECK(admitted(expectedId,tiled,claim)==want);
        if(!want)++rejects;
       }
    const Depth depths[]={Depth::rows8,Depth::ubwc8,Depth::ubwc10};
    auto image=y700frame::native(1904,3040);
    CHECK(image.tiled());
    for(bool packed:{false,true})for(Depth from:depths)for(Depth to:depths)for(bool newAddress:{false,true}){
        ++transitions;
        before::Panel b;paired::Panel p;
        DpOld a;DpNew n;
        a.gTiming.pack=n.gTiming.pack=packed; a.seed();n.seed();
        auto test=[&](Depth depth,bool offset){
            bool tiled=experiment::compressed(depth);
            Claim typed{key,depth==Depth::ubwc10?Producer::source110:Producer::source101,depth};
            CHECK(admitted(key,tiled,typed));
            auto g=tiled?image:y700frame::Image{y700frame::Layout::linear};
            auto x=makeTarget<before::Target>(depth,g);auto y=makeTarget<paired::Target>(depth,g);
            if(offset){x.base+=0x40000;x.flags+=tiled?0x40000:0;y.base=x.base;y.flags=x.flags;}
            b.programBase(x);p.programBase(y);
            uint32_t address=offset?0x50000:0x10000;
            a.stagePipe(0x100,address,g);a.stagePipe(0x200,address,g);
            n.stagePipe(0x100,address,g,depth);n.stagePipe(0x200,address,g,depth);
            Request r{tiled,depth,key};
            a.staged(address,r);n.staged(address,r);
            uint32_t ep=expected(kFormatBgra,depth),ed=expected(tiled||!packed?kFormatBgra:kFormat565,depth);
            for(unsigned lane=0;lane<2;++lane){
                uint64_t base=kMdp+kPipes[lane].base;
                if(b.hw.rd(base+kSrcFormat)!=ep)++oldFormatMistakes;
                if(p.hw.rd(base+kSrcFormat)!=ep)++newFormatMistakes;
                ++checks;
            }
            if(!matchesDP(a,ed)||a.expected()!=ed)++oldFormatMistakes;
            if(!matchesDP(n,ed)||n.expected()!=ed)++newFormatMistakes;
            CHECK(p.baseMatches(y,p.scalePending));CHECK(n.sourceRegistersMatch());
            // Readback of one half must reject a corrupt depth bit even when
            // no address/layout change happened; repair, then acknowledge.
            p.hw.wr(kMdp+kPipes[1].base+kSrcFormat,ep^ubwc::kFormatTenBit);
            CHECK(!p.baseMatches(y,false));p.hw.wr(kMdp+kPipes[1].base+kSrcFormat,ep);
            n.hw.wr(0x200+kSrcFormat,ed^ubwc::kFormatTenBit);
            CHECK(!n.sourceRegistersMatch());n.hw.wr(0x200+kSrcFormat,ed);
            CHECK(n.sourceRegistersMatch());
            CHECK(n.poll(r,address,false));
            Request stale=r;stale.identity=other;
            if(a.poll(stale,address,false))++oldStateMistakes;
            if(n.poll(stale,address,false))++newStateMistakes;
            stale=r;stale.samples=depth==Depth::ubwc10?Depth::ubwc8:Depth::ubwc10;
            if(a.poll(stale,address,false))++oldStateMistakes;
            if(n.poll(stale,address,false))++newStateMistakes;
            a.latched();n.latched();b.current=x;p.current=y;
            CHECK(n.gScan.samples==depth);
            if(tiled)CHECK(bool(n.expected()&ubwc::kFormatTenBit)==(depth==Depth::ubwc10));
            else CHECK(!(n.expected()&ubwc::kFormatTenBit));
            return y;
        };
        auto was=test(from,false),now=test(to,newAddress);
        if(from!=to&&experiment::compressed(from)&&experiment::compressed(to)&&!newAddress){
            CHECK(!paired::sameTarget(was,now));
            before::Target ba=makeTarget<before::Target>(from,image),bb=makeTarget<before::Target>(to,image);
            if(before::sameTarget(ba,bb))++oldStateMistakes;
            p.current=was;p.scalePending=false;
            CHECK(p.needsMatch(&now));
        }
        // Model wake invalidates the cached register state; a proven frame
        // is staged again. The production PM/DSC code is NOT under test.
        p.hw={};p.programmedValid=false;p.programBase(now);
        CHECK(p.baseMatches(now,p.scalePending));
        n.hw={};n.gScan={};n.seed();auto g=experiment::compressed(to)?image:y700frame::Image{y700frame::Layout::linear};
        n.stagePipe(0x100,0x10000,g,to);n.stagePipe(0x200,0x10000,g,to);
        Request r{g.tiled(),to,key};n.staged(0x10000,r);
        CHECK(n.sourceRegistersMatch());
    }
    CHECK(oldFormatMistakes>0&&oldStateMistakes>0&&newFormatMistakes==0&&newStateMistakes==0);
    std::printf("{\"assertions\":%llu,\"sample_conversion_assertions\":%llu,\"row_stride_padding_assertions\":%llu,\"transition_cases\":%llu,\"rejected_missing_or_wrong_fixture_claims\":%llu,\"old_format_mismatches\":%llu,\"new_format_mismatches\":%llu,\"old_identity_depth_mismatches\":%llu,\"new_identity_depth_mismatches\":%llu}\n",
       (unsigned long long)checks,(unsigned long long)colour,(unsigned long long)paddingChecks,(unsigned long long)transitions,(unsigned long long)rejects,(unsigned long long)oldFormatMistakes,(unsigned long long)newFormatMistakes,(unsigned long long)oldStateMistakes,(unsigned long long)newStateMistakes);
}
