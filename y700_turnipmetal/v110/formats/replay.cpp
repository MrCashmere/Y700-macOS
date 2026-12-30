// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Extracted fragments keep their original source licences; no register is mapped.
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include "Layout.h"
using VkFormat=uint32_t; using MTLPixelFormat=uint32_t; using IOSurfaceRef=uint32_t;
enum : uint32_t {VK_FORMAT_B8G8R8A8_UNORM=1,VK_FORMAT_B8G8R8A8_SRGB,VK_FORMAT_A2R10G10B10_UNORM_PACK32,VK_FORMAT_A2B10G10R10_UNORM_PACK32};
enum {MTLPixelFormatBGRA8Unorm=71, MTLPixelFormatBGRA8Unorm_sRGB=72};
uint32_t IOSurfaceGetPixelFormat(IOSurfaceRef s){return s;}
namespace old { /*OLD_OWN*/ }
namespace selected { /*SELECT_OWN*/ }
namespace newer {constexpr VkFormat tenBitFormat=VK_FORMAT_A2B10G10R10_UNORM_PACK32;
/*NEW_TEN*/
/*NEW_OWN*/
}
namespace ubwc {
/*FRAME_DEF*/
constexpr uint32_t kFormatTenBit=/*DX*/;
}
struct Pipe{uint32_t format[1];};
uint32_t fcPanel(Pipe ps,bool compressed,uint32_t clear){return /*PANEL_FC*/;}
uint32_t upPanel(Pipe ps,bool compressed,uint32_t clear){return /*PANEL_UP*/;}
namespace ub {
using namespace ubwc;
struct Word{uint32_t offset,value;};
constexpr Word kPipeWords[]={{40,0x100}}; // sample opaque config; only format/addresses are observed
constexpr uint32_t kOpModeDecompress=1, kErrorClear=1u<<31;
}
constexpr uint32_t kFormatBgra=/*BGRA*/,kFormat565=/*PACKED*/;
constexpr uint32_t kOpMode=0,kSrc2Addr=4,kYStride1=8,kUbwcError=12,kSrc0Addr=16,kYStride0=20,kSrcFormat=24,kOpModePeOverride=0x80000000;
std::array<uint32_t,128> regs;
uint32_t last=0;
void mmioWr(uint32_t reg,uint32_t value){regs.at(reg/4)=value;last=reg;}
struct Timing{bool pack; bool packed()const{return pack;}unsigned stride()const{return 4096;}}gTiming;
struct Scan{bool tiled,nextTiled;}gScan;
void programDma0(Timing,uint32_t){}
using namespace y700frame;
/*STAGE_PIPE*/
uint32_t expectedReadback(){return /*READBACK*/;}
unsigned assertions=0;
#define CHECK(x) do{++assertions;if(!(x)){std::fprintf(stderr,"format evidence changed: line %d\n",__LINE__);return 2;}}while(0)
int main(){
    constexpr auto source='&BGA', bg='BGRA', other='&w3r';
    CHECK(old::isOwnFormat(VK_FORMAT_B8G8R8A8_UNORM,source));
    CHECK(old::isOwnFormat(VK_FORMAT_B8G8R8A8_SRGB,source));
    CHECK(!old::isOwnFormat(VK_FORMAT_A2B10G10R10_UNORM_PACK32,source));
    CHECK(newer::isTenBit(MTLPixelFormatBGRA8Unorm,source));
    CHECK(!newer::isTenBit(MTLPixelFormatBGRA8Unorm_sRGB,source));
    CHECK(!newer::isTenBit(MTLPixelFormatBGRA8Unorm,bg));
    CHECK(!newer::isTenBit(MTLPixelFormatBGRA8Unorm,other));
    CHECK(newer::isOwnFormat(newer::tenBitFormat,source));
    CHECK(!newer::isOwnFormat(VK_FORMAT_B8G8R8A8_SRGB,source));
    CHECK(!newer::isOwnFormat(VK_FORMAT_A2R10G10B10_UNORM_PACK32,source));
    CHECK(newer::isOwnFormat(VK_FORMAT_A2R10G10B10_UNORM_PACK32,other));
    uint32_t missingPanel=0,missingDp=0,selectedPanel=0,selectedDp=0,cases=0;
    for(auto width:{64u,1920u,1904u,2560u,3840u}) for(auto height:{64u,1080u,1440u,2160u,3040u}){
        const SurfacePlane tile{0,width,height,width*4u,4,1,SurfaceCompressionAgx,1,UINT32_MAX};
        const auto tiled=classify(tile);
        CHECK(tiled.tiled() && tiled.flagsPitch && tiled.pitch>=width*4u);
        SurfacePlane regular=tile;regular.compressionType=0;
        CHECK(classify(regular).layout==Layout::linear);
        for(bool tileOn:{false,true})for(bool previous:{false,true})for(bool packed:{false,true}){
            gTiming.pack=packed;gScan={previous,tileOn};
            for(uint32_t dma:{0u,0x100u}){
                ++cases;const uint32_t address=0x10000+dma*1024;
                stagePipe(dma,address,tileOn?tiled:classify(regular));
                uint32_t dp=regs[(dma+kSrcFormat)/4],desired=expectedReadback();
                CHECK(last==dma+kSrcFormat && dp==desired);
                CHECK(regs[(dma+kSrc0Addr)/4]==address+(tileOn?tiled.flagsBytes:0));
                CHECK(regs[(dma+kYStride0)/4]==(tileOn?tiled.pitch:gTiming.stride()));
                Pipe ps{{kFormatBgra}};
                uint32_t panel=fcPanel(ps,tileOn,0),reference=upPanel(ps,tileOn,0);
                CHECK(bool(panel&ubwc::kFormatFrameMask)==tileOn && bool(dp&ubwc::kFormatFrameMask)==tileOn);
                const bool producerTen=tileOn&&newer::isTenBit(MTLPixelFormatBGRA8Unorm,source);
                CHECK(bool(reference&ubwc::kFormatTenBit)==producerTen);
                CHECK(selected::isOwnFormat(VK_FORMAT_B8G8R8A8_UNORM,source) && !selected::isOwnFormat(newer::tenBitFormat,source));
                bool selectedTen=tileOn&&selected::isOwnFormat(newer::tenBitFormat,source);
                if(selectedTen!=bool(panel&ubwc::kFormatTenBit))++selectedPanel;
                if(selectedTen!=bool(dp&ubwc::kFormatTenBit))++selectedDp;
                if(producerTen!=bool(panel&ubwc::kFormatTenBit))++missingPanel;
                if(producerTen!=bool(dp&ubwc::kFormatTenBit))++missingDp;
                if(!tileOn){CHECK(panel==kFormatBgra && dp==(packed?kFormat565:kFormatBgra));}
            }
        }
    }
    CHECK(selectedPanel==0 && selectedDp==0);
    CHECK(missingPanel==cases/2 && missingDp==cases/2);
    std::printf("{\"assertions\":%u,\"simulated_pipe_cases\":%u,\"new_producer_panel_depth_mismatch\":%u,\"new_producer_dp_depth_mismatch\":%u,\"eight_bit_panel_depth_mismatch\":%u,\"eight_bit_dp_depth_mismatch\":%u,\"hardware_tested\":false}\n",assertions,cases,missingPanel,missingDp,selectedPanel,selectedDp);
}
