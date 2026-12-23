// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <DisplayCopy.h>
#include <cassert>
#include <vector>

static void testDisplayCopy() {
    using namespace gopcompose;
    using namespace y700copy;
    constexpr unsigned w=3840,h=2160,pitch=7680;
    constexpr size_t bytes=size_t(pitch)*h;
    static_assert(bytes==16588800 && erhaidpext::kMappingBytes-bytes==24576);
    static_assert(scanoutFits(w,h,pitch,false) && !scanoutFits(w,h,pitch,true));
    static_assert(!scanoutFits(w,h,4*w,false) && !scanoutFits(4096,h,8192,false));
    static_assert(!scanoutFits(2560,1440,10240,true) && scanoutFits(1920,1080,pitch,true));
    static_assert(pack565(0x00ff0000)==0xf800 && pack565(0xff00ff00)==0x07e0);
    static_assert(pack565(0xff0000ff)==0x001f && pack565(0x00ffffff)==0xffff);
    for(unsigned p=0;p<=65535;p++)assert(pack565(expand565(uint16_t(p)))==p);

    // Padded IOSurface rows and guard sentinels around the complete mapping.
    std::vector<uint8_t> out(erhaidpext::kMappingBytes+32,0xa5);
    auto *dst=out.data()+16;
    std::vector<uint32_t> input(size_t(w+8)*h);
    uint32_t seed=41;
    for(auto &v:input)v=seed=seed*1664525u+1013904223u;
    const auto *data=reinterpret_cast<const uint8_t *>(input.data());
    RowSource src{data,4*(w+8),w,h,kFormatBGRA};
    Rect full{0,0,w,h};
    for(unsigned y=0;y<h;y++) {
        assert(linearRow(src,false,w,h,dst,pitch,full,int(y),false,{}));
        const auto *row=dst+y*pitch;
        for(unsigned x=0;x<w;x++) {
            uint32_t c=input[y*(w+8)+x];
            unsigned expected=(c>>19&31)*2048+(c>>10&63)*32+(c>>3&31);
            assert(row[2*x]+unsigned(row[2*x+1])*256==expected);
        }
    }
    Rect last{int(w-1),int(h-1),1,1};
    assert(!linearRow(src,false,w,h,dst,pitch,last,h-1,true,last));
    assert(!linearRow(src,true,w,h,dst,pitch,last,h-1,false,{}));
    src.rowBytes=pitch;
    assert(!linearRow(src,false,w,h,dst,pitch,last,h-1,false,{}));
    assert(!writeRow(dst,pitch,w,h,{int(w-1),0,2,1},0,data));
    assert(!writeRow(dst,pitch,w,h,{-1,0,1,1},0,data));
    assert(!writeRow(dst,pitch,w,h,full,h,data));
    assert(!writeRow(dst,4*w,w,h,full,h-1,data));
    // Cursor composition at the very last pixel must touch only two bytes.
    uint32_t white=0xffffffff, scratch=0;
    RowSource cursor{reinterpret_cast<const uint8_t *>(&white),4,1,1,kFormatBGRA};
    Overlay placement{true,int(w-1),int(h-1),{0,0,1,1}};
    std::vector<uint32_t> line(w,0xff000000);
    assert(blendOverlayRow(line.data(),&scratch,h-1,w-1,w,&cursor,placement,last)==1);
    auto *composed=reinterpret_cast<const uint8_t *>(line.data());
    uint8_t before=dst[bytes-3];
    assert(writeRow(dst,pitch,w,h,last,h-1,composed));
    assert(dst[bytes-3]==before && dst[bytes-2]==255 && dst[bytes-1]==255);
    for(int x=0;x<8;x++)for(int n=1;n<=17;n++){
        auto *row=dst+bytes-pitch;
        memset(row,0x55,64);
        assert(writeRow(dst,pitch,w,h,{x,int(h-1),n,1},h-1,composed));
        for(int j=0;j<64;j++)assert(row[j]==(j>=2*x && j<2*(x+n)?0:0x55));
    }
    for(unsigned i=0;i<16;i++)assert(out[i]==0xa5);
    for(size_t i=bytes+16;i<out.size();i++)assert(out[i]==0xa5);
    // Reusing the same physical address in FHD or QHD is still plain BGRA.
    for(unsigned width:{1920u,2560u}){
        unsigned height=width==1920?1080:1440;
        Rect row{0,int(height-1),int(width),1};
        assert(writeRow(dst,width*4,width,height,row,height-1,data));
        assert(memcmp(dst+size_t(height-1)*width*4,data,width*4)==0);
    }
}

// Use the generated composer's real scratch storage, scaler and overlay.
template<typename Display>
static void testPackedBand(Display &d) {
    using namespace gopcompose;
    constexpr int w=3840,h=2160;
    constexpr size_t bytes=size_t(w)*h*2;
    uint32_t base[4]={0,0,0xffff0000,0xff00ff00}, blue=0xff0000ff;
    RowSource source{reinterpret_cast<const uint8_t *>(base),8,2,2,kFormatBGRA};
    RowSource cursor{reinterpret_cast<const uint8_t *>(&blue),4,1,1,kFormatBGRA};
    Rect band{0,h-1,w,1}, last{w-1,h-1,1,1};
    Overlay overlay{true,w-1,h-1,{0,0,1,1}};
    Job job{};
    job.kind=Job::kFull;
    d.tables.init();
    typename Display::BandResult result{};
    d.composeBand(source,cursor,true,true,overlay,last,band,job,&result,nullptr,nullptr);
    const auto *row=d.fScanout+bytes-w*2;
    assert(!result.aborted && row[0]==0 && row[1]==0xf8);
    assert(row[w*2-4]==0xe0 && row[w*2-3]==0x07);
    assert(row[w*2-2]==31 && row[w*2-1]==0);
    job.kind=Job::kCursor;
    d.composeBand(source,{},true,false,{},{},last,job,&result,nullptr,nullptr);
    assert(!result.aborted && row[w*2-2]==0xe0 && row[w*2-1]==0x07);
    d.composeBand({}, {},false,false,{},{},last,job,&result,nullptr,nullptr);
    assert(!result.aborted && row[w*2-4]==0xe0 && row[w*2-3]==0x07);
    assert(row[w*2-2]==0 && row[w*2-1]==0);
    for(size_t i=bytes;i<erhaidpext::kMappingBytes;i++)assert(d.fScanout[i]==0);
    assert(d.backing.front()==17 && d.backing.back()==17);
}
