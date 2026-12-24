// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Both sides of the production call with fake IOSurface, IOKit and MMIO.
#include "dp_model.inc"
using gopcompose::Rect;
using y700frame::Present;
constexpr int kIOReturnSuccess = 0;
constexpr uint32_t A = erhaidpext::kFramebufferPhys, B = erhaidpext::kFramebufferBPhys;

struct IOSurface {
    y700frame::Image image;
    std::vector<uint8_t> data;
    uint64_t getLength() const { return data.size(); }
};
static IOSurface *ioSurfaceMemory(IOSurface *s) { return s; }
static y700frame::Image y700Image(IOSurface *s) { return s->image; }
static uint64_t invalidated;
static void invalidateForRead(const uint8_t *, uint64_t bytes) { invalidated = bytes; }
static void invalidateRows(const gopcompose::RowSource &,int64_t,int64_t,int64_t,int64_t) {}
struct IOService {
    bool online = true;
    int callPlatformFunction(bool, bool, void *a, void *b, void *c, void *d) {
        if (!online || uintptr_t(c)!=3 || uintptr_t(d)!=8) return -1;
        return sm8750dpout::present(uint32_t(uintptr_t(a)),*static_cast<Present *>(b)) ? 0 : -1;
    }
};
struct NativeGopDisplay {
    struct { uint32_t v_width=1920,v_height=1080; } fVideo;
    struct { unsigned generation=3; } fCatalog;
    static constexpr unsigned kSurfaceMaps=8;
    struct Mapped { bool cached=false; };
    bool fExtFlipSymbol=true, fExtTiled=false;
    Present fExtPending{};
    IOService service;
    uint32_t fExtFront=0,fExtBack=1, fDpAppliedTiming=8, fExtPhys[2]={A,B};
    uint8_t *fExtBufs[2]={sm8750dpout::slots.data()+16,sm8750dpout::slots.data()+16+(B-A)};
    uint8_t *fScanout=fExtBufs[0], *fScanoutTarget=fScanout;
    uint64_t fExtFlipFails=0,fExtLatchUsSum=0,fExtLatchUsMax=0,fExtFlips=0;
    IOService *ensureExtDp() { return &service; }
    bool externalDoubleActive() const {return true;}
    void setProperty(const char *,uint64_t,int) {}
    const uint8_t *surfaceBytes(IOSurface *s,IOSurface *,bool *cached) { *cached=true; return s->data.data(); }
    bool openSource(IOSurface *s,gopcompose::RowSource *glyph,Mapped *,bool) {
        *glyph = {s->data.data(),32,8,8,gopcompose::kFormatBGRA};
        return true;
    }
    bool extFlipPresent(Present);
    bool extCompressed(IOSurface *, IOSurface *,const gopcompose::Overlay &,Rect);
};
#include "ExtPresent.inc"

int main() {
    using namespace sm8750dpout;
    using namespace sm8750dp;
    auto mode = [](DpTiming t) {
        EdidInfo e{};
        e.modeCount = 1;
        e.modes[0] = {t,0,true};
        const auto m = buildDpExternalModes(e,{kDpHbr3Khz,4},DpPixelFormat::Rgb8);
        assert(m.count==1);
        return m.modes[0];
    };
    const auto hd = mode({148500,1920,280,88,44,1080,45,4,5,true,true});
    const auto small = mode({74250,1280,370,110,40,720,30,5,5,true,true});
    const auto qhd = mode({241700,2560,160,48,32,1440,41,3,5,true,false});
    const auto uhd = mode({594000,3840,560,176,88,2160,90,8,10,true,true});
    assert(start(hd) && gFrontPhys==A);
    NativeGopDisplay display;
    auto image = y700frame::native(1920,1080);
    assert(image.flagsBytes==36864 && image.bytes==8392704 && image.flagsPitch==128);
    image.offset=4096;
    IOSurface base{image, std::vector<uint8_t>(image.bytes+image.offset-1,0x67)};
    IOSurface cursor{{}, std::vector<uint8_t>(8*8*4)};
    for (unsigned i=0; i<cursor.data.size(); ++i) cursor.data[i]=uint8_t(i);
    auto tiled = [&]{return display.extCompressed(&base,nullptr,{},{});};
    auto withCursor = [&]{return display.extCompressed(&base,&cursor,{true,-2,-3},{0,0,6,5});};
    const auto before=writes;
    assert(!tiled() && !invalidated);
    base.data.push_back(0x8d);
    base.data[image.offset]=0x44;
    base.data[image.offset+image.flagsBytes]=0x55;
    layoutReady=false;
    assert(!tiled() && !mapped);
    layoutReady=true;
    display.fCatalog.generation++;
    assert(!tiled() && !mapped);
    display.fCatalog.generation--;
    reg(kCtlBase+kCtlFetchActive)=2;
    assert(!withCursor() && writes==before && !mapped);
    reg(kCtlBase+kCtlFetchActive)=0;
    Present bad{1920,1080,true};
    bad.source={base.data.data(),nullptr,image.bytes-1};
    assert(!present(B,bad) && !present(A,bad));
    bad.cursor={1919,0,2,2};
    assert(!present(B,bad) && !mapped);
    assert(withCursor() && display.fExtFront==1 && gFrontPhys==B && display.fExtTiled);
    assert(invalidated==image.bytes);
    auto *dst=display.fExtBufs[1];
    assert(!memcmp(dst,base.data.data()+image.offset,image.bytes) && dst[image.bytes]==0xa5);
    assert(reg(kDma0+kSrc0Addr)==B+36864 && reg(kDma0+kSrc2Addr)==B);
    assert(reg(kDma0+kYStride0)==7680 && reg(kDma0+kYStride1)==128);
    assert(reg(kDma0+kOpMode)==(kOpModePeOverride|ub::kOpModeDecompress));
    for (auto word: ub::kPipeWords) assert(reg(kDma0+word.offset)==word.value);
    assert(reg(kDma1+kSrc0Addr)==B+erhaidpext::kCursorOffset && reg(kDma1+kSrcSize)==(5u<<16|6));
    for (unsigned y=0;y<5;y++)
        assert(!memcmp(dst+erhaidpext::kCursorOffset+y*2048,cursor.data.data()+32*(y+3)+8,24));
    assert(reg(kCtl1+kCtlPipeActive)==3 && reg(kLm4+lmStage(1)+kLmFgSrcSel)==0xc001u);
    stuckFlush=true;
    assert(!tiled() && display.fExtPending.poll && gScan.pending==A && gFrontPhys==B);
    assert(!display.fExtPending.source.base);
    base.data[image.offset]=0x99;
    assert(!tiled() && !display.extFlipPresent(display.fExtPending));
    assert(display.fExtBufs[0][0]==0x44);
    stuckFlush=false;
    assert(display.extFlipPresent(display.fExtPending) && gFrontPhys==A && !display.fExtPending.poll);
    assert(reg(kCtl1+kCtlPipeActive)==1 && reg(kLm4+lmStage(1)+kLmFgSrcSel)==kNoSource);
    assert(display.extFlipPresent({1920,1080}) && !display.fExtTiled);
    assert(!reg(kDma0+kSrc2Addr) && !reg(kDma0+kYStride1) && reg(kDma0+kSrcFormat)==kFormatBgra);
    assert(reg(kDma0+kUnpack)==kUnpackBgra && reg(kDma0+kCdpCntl)==kCdpCntlDefault);
    assert(tiled() && gFrontPhys==A);
    reg(kDma0+kUbwcError)=1;
    assert(!tiled() && gScan.disabled && !display.fExtTiled && gFrontPhys==B);
    assert(!dst[0] && !dst[1920*1080*4-1] && !tiled());
    assert(display.extFlipPresent({1920,1080}));
    stop();
    assert(!mapped && !gScan.disabled && !gScan.pending);
    for (unsigned i=0; i<16; ++i) assert(slots[i]==0xa5 && slots[slots.size()-i-1]==0xa5);
    assert(start(small));
    const auto low = y700frame::native(1280,720);
    assert(low.tiled() && low.pitch==5120 && low.flagsBytes==24576);
    Present p{1280,720,true};
    p.source={base.data.data(),nullptr,low.bytes};
    assert(present(B,p) && reg(kDma0+kSrc0Addr)==B+low.flagsBytes && reg(kDma0+kYStride0)==5120);
    stuckFlush=true;
    assert(!present(A,p) && p.queued && gScan.pending==A);
    stuckStop=true;
    stop();
    assert(active() && mapped && !start(qhd) && gScan.pending==A);
    stuckFlush=stuckStop=false;
    stop();
    assert(!mapped && !gScan.pending && !gScan.tiled);
    assert(start(qhd) && !tiled() && !mapped && reg(kDma0+kYStride0)==10240);
    stop();
    assert(start(uhd) && !tiled() && !mapped && reg(kDma1+kSrcFormat)==kFormat565);
    stop();
    assert(start(hd) && withCursor());
    connected = false;
    assert(!tiled());
    stop();
    assert(!mapped && !active() && !lock.held);
    printf("PASS DP UBWC 720p/1080p slots %#x/%#x, guarded copy, cursor, late latch, decoder rollback, QHD/4K linear, disconnect\n",A,B);
}
