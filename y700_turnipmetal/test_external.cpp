// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Both sides of the production call with fake IOSurface, IOKit and MMIO.
[[maybe_unused]] static unsigned startEpoch=7;
#include "dp_model.inc"
#ifdef Y700_TM03
namespace sm8750dpout {
bool start(const sm8750dp::DpExternalTiming &t,bool compressed=false) {
    return start(t,compressed,&startEpoch,startEpoch);
}
}
#endif
using gopcompose::Rect;
using y700frame::Present;
constexpr int kIOReturnSuccess = 0;
constexpr uint32_t A = erhaidpext::kFramebufferPhys, B = erhaidpext::kFramebufferBPhys;
namespace win = y700window;
static std::vector<uint8_t> windows[2];
static bool failMap, failPublish, failRelease;
static bool pinned[2];
static bool failSecondUnpin;
static unsigned retiredWindows, retireAttempts, stoppedPins[2];
#ifdef Y700_TM03
static bool loseLayoutOnPin;
static bool lostWindow;
static unsigned releases[2];
extern "C" bool y700_dp_window_live(uint32_t addr,uint32_t w,uint32_t h) {
    assert(lock.held && win::supported(w,h));
    const int direct=win::directIndex(addr), copy=win::index(addr);
    assert(direct>=0 || copy>=0);
    return !lostWindow && (direct>=0 ? pinned[direct] : !windows[copy].empty());
}
#endif
static win::Pin pinResult=win::Pin::ready;
extern "C" uint64_t y700_dp_pool_bytes() {
    assert(lock.held);
    return windows[0].size()+windows[1].size();
}
extern "C" win::Pin y700_dp_pin(uint32_t w,uint32_t h,unsigned i,const win::Source *src) {
    assert(win::supported(w,h) && i<2 && lock.held && !pinned[i]);
    assert(src && src->surface && src->surface==src->memory && !src->offset);
    pinned[i]=pinResult==win::Pin::ready;
#ifdef Y700_TM03
    if (pinResult==win::Pin::retained) pinned[i]=true;
    if (loseLayoutOnPin) sm8750dpout::layoutReady=false;
#endif
    return pinResult;
}
extern "C" bool y700_dp_unpin(unsigned i) {
    assert(lock.held && i<2 && pinned[i]);
    assert(sm8750dpout::gFrontPhys!=win::direct(i));
    if (failRelease) return false;
#ifdef Y700_TM03
    ++releases[i];
#endif
    pinned[i]=false;
    return true;
}
extern "C" uint8_t *y700_dp_window_begin(uint32_t w,uint32_t h,unsigned i) {
    assert(win::supported(w,h) && i<2 && lock.held);
    if (failMap) return nullptr;
    const auto n=y700frame::native(w,h).bytes+win::cursorBytes;
    if (windows[i].empty()) for (auto &w : windows) w.resize(n);
    assert(windows[i].size()==n);
    return windows[i].data();
}
extern "C" bool y700_dp_window_publish(unsigned i) {
    assert(i<2 && !windows[i].empty() && lock.held);
    return !failPublish;
}
namespace sm8750dpu {
static IOLock panelLock, *gLock=&panelLock;
static struct { void *buffer[2]; } dpMemory{};
static struct {
    bool dpPinned() { return pinned[0] || pinned[1]; }
    bool dpUnpin(unsigned i) {
        assert(lock.held && panelLock.held && !sm8750dpout::reg(sm8750dpout::kIntf0+sm8750dpout::kIntfStatus));
        if (!i) ++retireAttempts;
        if (!pinned[i]) return true;
        if (failRelease || (i==1 && failSecondUnpin)) return false;
        pinned[i]=false;
        ++stoppedPins[i];
        return true;
    }
    bool dpClose(decltype(dpMemory) &) {
        assert(panelLock.held && !dpPinned());
        if (failRelease) return false;
        ++retiredWindows;
        for (auto &w:windows) w.clear();
        return true;
    }
} gFlipper;
}
#include "StopWindows.inc"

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
    bool fExternal=true,fExtFlipWanted=true,fExtOnline=true;
    uint32_t fDpRequestedTiming=8;
    bool extFrameActive(uint32_t,uint32_t) const;
    Present fExtPending{};
    IOService service;
    uint32_t fExtFront=0,fExtBack=1, fDpAppliedTiming=8, fExtPhys[2]={A,B};
    uint8_t *fExtBufs[2]={sm8750dpout::slots.data()+16,sm8750dpout::slots.data()+16+(B-A)};
    uint8_t *fScanout=fExtBufs[0], *fScanoutTarget=fScanout;
    uint64_t fExtFlipFails=0,fExtLatchUsSum=0,fExtLatchUsMax=0,fExtFlips=0;
    IOService *ensureExtDp() { return &service; }
    bool externalDoubleActive() const {return erhaidpext::doubleBuffered(fVideo.v_width,fVideo.v_height);}
    uint64_t frameBytes=0, poolBytes=0, direct=0;
    void setProperty(const char *key,uint64_t value,int) {
        if (!strcmp(key,"ext-ubwc-frame-bytes")) frameBytes=value;
        if (!strcmp(key,"ext-ubwc-pool-bytes")) poolBytes=value;
        if (!strcmp(key,"ext-ubwc-direct")) direct=value;
    }
    const uint8_t *surfaceBytes(IOSurface *s,IOSurface *,bool *cached) { *cached=true; return s->data.data(); }
    bool openSource(IOSurface *s,gopcompose::RowSource *glyph,Mapped *,bool) {
        *glyph = {s->data.data(),32,8,8,gopcompose::kFormatBGRA};
        return true;
    }
    uint32_t fExtDirect=0;
    bool extFlipPresent(Present,bool *retryCopy=nullptr);
    bool extCompressed(IOSurface *, IOSurface *,const gopcompose::Overlay &,Rect);
};
#include "ExtPresentTest.inc"
#include "test_stop.inc"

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
    const auto q240 = mode({972680,2560,160,48,32,1440,50,3,5,true,false});
    const auto uhd = mode({594000,3840,560,176,88,2160,90,8,10,true,true});
    testStop(hd,qhd,q240,uhd);
    {
        // A high-rate QHD raster with a short vertical back porch needs
        // the fetch to begin in the preceding front porch.
        const auto shortBlank = mode({486330,2560,160,32,64,1440,12,3,5,true,false});
        assert(start(shortBlank));
        const uint32_t vfp = shortBlank.vertical.frontPorch;
        const uint32_t early = vfp < 15u ? vfp : 15u;
        assert(early && (reg(kIntf0+kIntfConfig) & kIntfCfgProgFetch));
        assert(reg(kIntf0+kIntfProgFetch) ==
               (uint32_t(shortBlank.vertical.total) - early) * shortBlank.horizontal.total + 1u);
        stop();
        assert(!active() && gFrontPhys == A);
    }
#ifdef Y700_TM03
    badLatch=kIntf0+kIntfEn;
    assert(!start(hd) && !active() && !bwWidth && !bwHz);
    badLatch=0;
#endif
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
#ifdef Y700_TM03
    const auto stage=kLm4+lmStage(1)+kLmFgSrcSel;
    reg(stage)=0xc001u;
    assert(!display.extFlipPresent(display.fExtPending) && gFrontPhys==B && gScan.pending==A);
    reg(stage)=kNoSource;
#endif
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
    stuckStop=false;
    const auto lowWrites=writes;
    stop();
    assert(active() && mapped && gScan.pending==A && gFrontPhys==B && writes==lowWrites);
    reg(kCtl1+kCtlFlush)=0;
    stuckStop=true;
    stop();
    assert(active() && mapped && gScan.pending==A && reg(kIntf0+kIntfStatus));
    stuckFlush=stuckStop=false;
#ifdef Y700_TM03
    stuckActive=kCtl1+kCtlFetchActive;
    stop();
    assert(active() && mapped && gScan.pending==A && bwWidth==1280);
    stuckActive=UINT32_MAX;
#endif
    stop();
    assert(!mapped && !gScan.pending && !gScan.tiled);
    assert(start(qhd) && !tiled() && !mapped && reg(kDma0+kYStride0)==10240);
    stop();
    assert(start(uhd) && !tiled() && !mapped && reg(kDma1+kSrcFormat)==kFormat565);
    stop();
    for (const auto &timing : {qhd,q240,uhd}) {
        assert(start(timing));
        const uint32_t width=gTiming.width,height=gTiming.height;
        const bool dual=gTiming.dual, packed=gTiming.packed();
        const auto layout=y700frame::native(width,height);
        const auto fallbackPitch=gTiming.stride();
        const auto fmt=packed?kFormat565:kFormatBgra;
        const auto mux=reg(kIntf0+kIntfConfig2),merge=reg(kMerge2+kMergeMode);
        NativeGopDisplay screen;
        screen.fVideo={width,height};
        assert(!screen.externalDoubleActive() && screen.extFrameActive(width,height));
        IOSurface src{layout,std::vector<uint8_t>(layout.bytes,0x72)};
        src.data[0]=0x8c;
        src.data.back()=0x5a;
        const int32_t x=int32_t(width/2)-4;
        auto show = [&]{return screen.extCompressed(&src,&cursor,{true,x,50},{x,50,8,8});};
        auto plain = [&]{return screen.extFlipPresent({width,height});};
        const auto previous=writes;
        Present wrong{width,height,true};
        assert(!present(A,wrong) && !present(win::first,wrong));
        screen.fExtOnline=false;
        assert(!show());
        screen.fExtOnline=true;
        const uint32_t cursorPipe=dual?dma2.base:kDma1;
        reg(kCtlBase+kCtlPipeActive)=dual?4u:2u;
        assert(!show() && !gScan.windows);
        reg(kCtlBase+kCtlPipeActive)=0;
        failMap=true;
        assert(!show() && !mapped);
        failMap=false;
        failPublish=true;
        assert(!show() && !mapped && writes==previous && gFrontPhys==A);
        failPublish=false;
        assert(show() && screen.fExtTiled && !mapped && gFrontPhys==win::first);
        assert(screen.fExtFront==0 && screen.fScanout==screen.fExtBufs[0]);
        assert(!memcmp(windows[0].data(),src.data.data(),layout.bytes));
        assert(!memcmp(windows[0].data()+layout.bytes,cursor.data.data(),32));
        assert(reg(cursorPipe+kSrc0Addr)==win::first+layout.bytes);
        assert(reg(cursorPipe+kUnpack)==kUnpackBgra);
        assert(reg(cursorPipe+kOutXy)==(50u<<16|uint32_t(x)));
        assert(reg(kCtl1+kCtlPipeActive)==(dual?7u:3u));
        for (unsigned i=0; i<(dual?2u:1u); ++i) {
            const auto dma=i?kDma1:kDma0, lm=i?kLm5:kLm4;
            assert(reg(dma+kSrc0Addr)==win::first+layout.flagsBytes && reg(dma+kSrc2Addr)==win::first);
            assert(reg(dma+kYStride0)==layout.pitch && reg(dma+kYStride1)==layout.flagsPitch);
            assert(reg(dma+kSrcXy)==i*(width/2) && reg(dma+kOutXy)==i*(width/2));
            assert(reg(dma+kSrcFormat)==(kFormatBgra|ub::kFormatFrameUbwc));
            assert(reg(lm+lmStage(1)+kLmFgSrcSel)==(dual?0xc002u:0xc001u));
        }
#ifdef Y700_TM03
        // An all-ones decoder status is not evidence of an actual decode fault.
        const auto beforeError=writes;
        for (unsigned i=0; i<(dual?2u:1u); ++i) {
            const auto addr=(i?kDma1:kDma0)+kUbwcError;
            reg(addr)=UINT32_MAX;
            assert(!show() && writes==beforeError && !gScan.disabled && gFrontPhys==win::first);
            assert(!gScan.pending && !screen.fExtPending.poll && reg(addr)==UINT32_MAX);
            reg(addr)=0;
        }
        if (dual) {
            reg(kDma0+kUbwcError)=1;
            reg(kDma1+kUbwcError)=UINT32_MAX;
            assert(!show() && writes==beforeError && !gScan.disabled && reg(kDma0+kUbwcError)==1);
            reg(kDma0+kUbwcError)=reg(kDma1+kUbwcError)=0;
        }
#endif
        src.data[0]=0x11;
        stuckFlush=true;
        assert(!show() && screen.fExtPending.poll && gScan.pending==win::base(1));
        assert((lastFlush&dmaFlush(dual))==dmaFlush(dual));
        src.data[0]=0x33;
        assert(!show() && !plain() && windows[1][0]==0x11 && windows[0][0]==0x8c);
        stuckFlush=false;
        badLatch=(dual?kDma1:kDma0)+kSrc2Addr;
        assert(!screen.extFlipPresent(screen.fExtPending) && gScan.pending==win::base(1));
        assert(gFrontPhys==win::first && screen.fExtPending.poll);
        badLatch=0;
#ifdef Y700_TM03
        lostWindow=true;
        const auto copyWrites=writes;
        assert(!screen.extFlipPresent(screen.fExtPending) && writes==copyWrites);
        assert(screen.fExtPending.poll && gFrontPhys==win::first && gScan.pending==win::base(1));
        lostWindow=false;
#endif
        assert(screen.extFlipPresent(screen.fExtPending) && gFrontPhys==win::base(1));
        const unsigned beforePlain[2]={formatWrites[0],formatWrites[1]};
        assert(plain() && !screen.fExtTiled && gFrontPhys==A);
        assert(formatWrites[0]>beforePlain[0] && lastFormatOrder[0]>lastSrc0Order[0]);
        if (dual) assert(formatWrites[1]>beforePlain[1] && lastFormatOrder[1]>lastSrc0Order[1]);
        assert(reg(kCtl1+kCtlPipeActive)==pipes(dual));
        for (unsigned i=0; i<(dual?2u:1u); ++i) {
            const auto dma=i?kDma1:kDma0;
            assert(reg(dma+kSrcFormat)==fmt && reg(dma+kSrc0Addr)==A && !reg(dma+kSrc2Addr));
            assert(reg(dma+kYStride0)==fallbackPitch && !reg(dma+kYStride1));
            assert(reg(dma+kUnpack)==(packed?kUnpack565:kUnpackBgra));
        }
        assert(show());
        reg((dual?kDma1:kDma0)+kUbwcError)=1;
        assert(!show() && !screen.fExtTiled && gScan.disabled && gFrontPhys==A && mapped);
        assert(!slots[16] && !slots[16+uint64_t(fallbackPitch)*height-1]);
        assert(reg(kDma0+kSrcFormat)==fmt && (!dual || reg(kDma1+kSrcFormat)==fmt));
        assert(reg(kIntf0+kIntfConfig2)==mux && reg(kMerge2+kMergeMode)==merge);
        failRelease=true;
        stop();
        assert(active() && !windows[0].empty() && !start(hd));
#ifdef Y700_TM03
        assert(bwWidth==width && bwHz==gTiming.refreshHz);
#endif
        failRelease=false;
        stop();
        assert(!active() && !mapped && windows[0].empty() && windows[1].empty());
        assert(start(timing));
        screen.fExtDirect=1;
        invalidated=0;
        pinResult=win::Pin::blocked;
        assert(!show() && !invalidated && gFrontPhys==A && !screen.fExtPending.poll);
#ifdef Y700_TM03
        const auto rollbackWrites=writes, released=releases[0];
        assert(!gScan.retiring); // blocked is not permission to unpin
        pinResult=win::Pin::retained;
        assert(!show() && pinned[0] && gScan.retiring==1 && !screen.fExtPending.poll);
        pinResult=win::Pin::ready;
        failRelease=true;
        assert(!show() && pinned[0] && gScan.retiring==1 && writes==rollbackWrites);
        failRelease=false;
        pinResult=win::Pin::blocked;
        assert(!show() && !pinned[0] && !gScan.retiring && releases[0]==released+1);
        // Mapping succeeded but the post-pin layout check failed.
        pinResult=win::Pin::ready;
        loseLayoutOnPin=failRelease=true;
        assert(!show() && pinned[0] && !gScan.pending && gScan.retiring==1);
        loseLayoutOnPin=failRelease=false;
        layoutReady=true;
        assert(writes==rollbackWrites && gFrontPhys==A);
#endif
        pinResult=win::Pin::ready;
        assert(show() && gFrontPhys==win::direct(0) && pinned[0] && !pinned[1]);
#ifdef Y700_TM03
        assert(!gScan.retiring && releases[0]==released+2);
#endif
        assert(screen.direct && !screen.poolBytes && screen.frameBytes==layout.bytes);
        assert(reg(cursorPipe+kSrc0Addr)==directCursor(0));
        assert(!memcmp(frameStores()+(directCursor(0)-A),cursor.data.data(),32));
        assert(reg(kDma0+kSrc2Addr)==win::direct(0) && !invalidated);
        if (dual) assert(reg(kDma1+kSrc0Addr)==win::direct(0)+layout.flagsBytes);
        stuckFlush=true;
        assert(!show() && pinned[0] && pinned[1] && screen.fExtPending.poll);
        assert(!screen.fExtPending.source.direct.surface && !screen.fExtPending.source.direct.memory);
        stuckFlush=false;
#ifdef Y700_TM03
        // Each poll must keep both scanout slots pinned without resubmitting.
        const auto pollWrites=writes;
        unsigned mismatches=0;
        auto rejectReadback = [&](uint32_t off,uint32_t wrong) {
            const auto saved=reg(off);
            assert(saved!=wrong);
            reg(off)=wrong;
            assert(!screen.extFlipPresent(screen.fExtPending));
            assert(pinned[0] && pinned[1] && screen.fExtPending.poll && writes==pollWrites);
            assert(gFrontPhys==win::direct(0) && gScan.pending==win::direct(1));
            reg(off)=saved;
            ++mismatches;
        };
        rejectReadback(kCtl1+kCtlIntfActive,0);
        rejectReadback(kCtl1+kCtlLayerActive,0);
        rejectReadback(kCtl1+kCtlIntfMaster,1);
        for (auto off : {kIntfMux,kIntfConfig2,kIntfDataHctl,kIntfActiveDataHctl})
            rejectReadback(kIntf0+off,reg(kIntf0+off)^1u);
        layoutReady=false;
        assert(!screen.extFlipPresent(screen.fExtPending) && writes==pollWrites);
        layoutReady=true;
        lostWindow=true;
        assert(!screen.extFlipPresent(screen.fExtPending) && writes==pollWrites);
        lostWindow=false;
        assert(pinned[0] && pinned[1] && screen.fExtPending.poll && gFrontPhys==win::direct(0));
        if (dual) {
            rejectReadback(kCtl1+kMergeActive,0);
            rejectReadback(kMerge2+kMergeMode,0);
            rejectReadback(kCtl1+kDscActive,kPair);
        } else {
            rejectReadback(kCtl1+kMergeActive,kMerge2Bit);
            rejectReadback(kCtl1+kDscActive,kPair);
        }
        rejectReadback(cursorPipe+kOutXy,0);
        for (auto off : {kSrcSize,kOutSize,kSrcXy,kYStride0,kSrcFormat,kUnpack,kOpMode})
            rejectReadback(cursorPipe+off,reg(cursorPipe+off)^1u);
        rejectReadback(cursorPipe+kOpMode,UINT32_MAX);
        for (unsigned i=0; i<(dual?2u:1u); ++i) {
            const auto dma=i?kDma1:kDma0;
            const auto lm=i?kLm5:kLm4;
            rejectReadback(lm+kLmOutSize,0);
            rejectReadback(lm+kLmOpMode,UINT32_MAX);
            rejectReadback(lm+lmStage(0)+kLmFgSrcSel,kNoSource);
            rejectReadback((i?kLm5:kLm4)+lmStage(1)+kLmFgSrcSel,kNoSource);
            rejectReadback(dma+kOpMode,UINT32_MAX);
            rejectReadback(dma+kOpMode,ub::kOpModeDecompress);
            for (auto off : {kSrcSize,kOutSize,kOutXy})
                rejectReadback(dma+off,reg(dma+off)^1u);
        }
        rejectReadback(kIntf0+kIntfEn,UINT32_MAX);
        printf("PASS DP %ux%u %s retained both slots on %u latch mismatches without writes\n",
               width,height,dual?"split":"single",mismatches);
#endif
        badLatch=cursorPipe+kSrc0Addr;
        assert(!screen.extFlipPresent(screen.fExtPending) && pinned[0] && pinned[1]);
        badLatch=(dual?kDma1:kDma0)+kUnpack;
        assert(!screen.extFlipPresent(screen.fExtPending) && pinned[0] && pinned[1]);
        badLatch=0;
#ifdef Y700_TM03
        // A confirmed latch can still lose the TLB ack for the old surface.
        failRelease=true;
        assert(screen.extFlipPresent(screen.fExtPending) && pinned[0] && pinned[1]);
        assert(gScan.retiring==1 && !gScan.disabled && !screen.fExtPending.poll);
        const auto heldWrites=writes;
        assert(!show() && pinned[0] && pinned[1] && writes==heldWrites && gFrontPhys==win::direct(1));
        failRelease=false;
        assert(show() && pinned[0] && !pinned[1] && gFrontPhys==win::direct(0));
        assert(show() && !pinned[0] && pinned[1]);
        // Fall back to linear while both direct mappings are quarantined.
        const auto done0=releases[0], done1=releases[1];
        failRelease=true;
        assert(show() && gScan.retiring==2 && gFrontPhys==win::direct(0));
        assert(plain() && gFrontPhys==A && pinned[0] && pinned[1] && gScan.retiring==3);
        assert(!show() && gScan.retiring==3 && !screen.fExtPending.poll);
        failRelease=false;
        assert(show() && !gScan.retiring && pinned[0] && !pinned[1]);
        assert(releases[0]==done0+1 && releases[1]==done1+1);
        assert(show() && !pinned[0] && pinned[1]);
        printf("PASS DP %ux%u %s transient decoder reads, unsubmitted and retired direct slots, linear recovery\n",
               width,height,dual?"split":"single");
#else
        assert(screen.extFlipPresent(screen.fExtPending) && !pinned[0] && pinned[1]);
#endif
        assert(gFrontPhys==win::direct(1) && !invalidated && windows[0].empty() && windows[1].empty());
        pinResult=win::Pin::copy;
        assert(show() && !pinned[1] && gFrontPhys==win::first && invalidated==layout.bytes);
        assert(!screen.direct && screen.poolBytes==2*(layout.bytes+win::cursorBytes));
        pinResult=win::Pin::ready;
        assert(screen.extCompressed(&src,nullptr,{},{}) && pinned[1]);
        assert(plain() && !pinned[1] && gFrontPhys==A);
        assert(!screen.direct && !screen.frameBytes && screen.poolBytes==2*(layout.bytes+win::cursorBytes));
        assert(show() && pinned[0]);
        stuckFlush=true;
        assert(!show() && pinned[1]);
        stuckStop=true;
        stop();
        assert(active() && pinned[0] && pinned[1]);
        const auto front=gFrontPhys, pending=gScan.pending;
        const auto attempted=retireAttempts, retired=retiredWindows;
        const auto p0=stoppedPins[0], p1=stoppedPins[1];
        stuckStop=false;
        stop();
        resetFront();
        assert(active() && pinned[0] && pinned[1] && gFrontPhys==front && gScan.pending==pending);
        assert(!start(hd) && retireAttempts==attempted && !show() && !screen.extFlipPresent(screen.fExtPending));
        reg(kCtl1+kCtlFlush)=0; // late acknowledgement, not polled by the producer
        stuckFlush=stuckStop=false;
#if defined(Y700_DOCK_SLEEP) || defined(Y700_TM03)
        // INTF0 stopped, but the retiring CTL still reports a fetcher.
        // Neither the current nor the unconfirmed frame can be reused.
        stuckActive=kCtl1+kCtlFetchActive;
        stop();
        assert(active() && pinned[0] && pinned[1] && !start(hd));
#ifdef Y700_TM03
        assert(bwWidth==width && bwHz==gTiming.refreshHz);
#endif
        stuckActive=UINT32_MAX;
#endif
        assert(retireAttempts==attempted);
        stuckFlush=true;
        const unsigned flushes=flushWrites;
        stop();
        assert(active() && pinned[0] && pinned[1] && retireAttempts==attempted && flushWrites==flushes+1);
        assert(gFrontPhys==front && gScan.pending==pending && !start(hd));
        stuckFlush=false;
        failSecondUnpin=true;
        stop();
        assert(active() && !pinned[0] && pinned[1] && !start(hd) && retiredWindows==retired);
        assert(stoppedPins[0]==p0+1 && stoppedPins[1]==p1 && gScan.pending==pending && gFrontPhys==front);
        const auto afterPartial=writes;
        for (auto value : {UINT32_MAX,1u}) {
            reg(kCtl1+kCtlPipeActive)=value;
            stop();
            assert(active() && writes==afterPartial && pinned[1] && !pinned[0]);
        }
        reg(kCtl1+kCtlPipeActive)=0;
#ifdef Y700_TM03
        assert(bwWidth==width && bwHz==gTiming.refreshHz);
#endif
        failSecondUnpin=false;
        stop();
        assert(!active() && !pinned[0] && !pinned[1]);
        assert(stoppedPins[0]==p0+1 && stoppedPins[1]==p1+1 && retiredWindows==retired+1);
        assert(flushWrites==flushes+1 && !sm8750dpu::panelLock.held);
#ifdef Y700_TM03
        assert(!bwWidth && !bwHz);
#endif
        printf("PASS DP direct %ux%u no base copy, late latch, retry, unplug\n",width,height);
        printf("PASS DP UBWC %ux%u %s, late latch, cursor, decoder recovery, pinned teardown\n",
               width,height,dual?"split":"single");
    }
    {
        // QHD (single mixer, as used by 120 Hz) uses the same UBWC path.
        // SRC_FORMAT must be committed after the addresses and rewritten
        // on every compressed frame, not only when the layout changes.
        assert(start(qhd));
        const auto q = y700frame::native(2560,1440);
        IOSurface qsrc{q, std::vector<uint8_t>(q.bytes,0x66)};
        NativeGopDisplay qscreen;
        qscreen.fVideo = {2560,1440};
        const unsigned before[2] = {ubwcFormatWrites[0],ubwcFormatWrites[1]};
        assert(qscreen.extCompressed(&qsrc,nullptr,{},{}) && qscreen.fExtTiled);
        assert(ubwcFormatWrites[0] == before[0] + 1);
        assert(lastFormatOrder[0] > lastSrc0Order[0]);
        const unsigned again[2] = {ubwcFormatWrites[0],ubwcFormatWrites[1]};
        assert(qscreen.extCompressed(&qsrc,nullptr,{},{}) && qscreen.fExtTiled);
        assert(ubwcFormatWrites[0] == again[0] + 1);
        assert(lastFormatOrder[0] > lastSrc0Order[0]);
        stop();
    }
    // DP link DSC and framebuffer UBWC are independent. The frame flip
    // must preserve the encoder pair and the panel's own DSC assignment.
    reg(ctl(0))=reg(ctl(1))=15;
    reg(kCtlBase+kDscActive)=3;
    dscGranted=true;
    auto dscActive = []{
        IOLockLock(gLock);
        bool ok = gPair.owned && gPair.latched();
        IOLockUnlock(gLock);
        return ok;
    };
    assert(reservePair(7) && start(qhd8::target,true) && dscActive());
#ifdef Y700_TM03
    assert(bwWidth==2560 && bwHz==240);
#endif
    dscGranted=false;
    const auto qImage=y700frame::native(2560,1440);
    Present qFrame{2560,1440,true};
    std::vector<uint8_t> qBytes(qImage.bytes,0x55);
    qFrame.source={qBytes.data(),nullptr,qImage.bytes};
#ifdef Y700_TM03
    badLatch=kCtl1+kDscActive;
    assert(!present(0,qFrame) && qFrame.queued && gFrontPhys==A && gScan.pending==win::first);
    badLatch=0;
    qFrame.source={};
    qFrame.poll=true;
    reg(kCtl1+kMergeActive)=kMerge2Bit;
    assert(!present(0,qFrame) && qFrame.queued && gFrontPhys==A);
    reg(kCtl1+kMergeActive)=0;
    reg(kIntf0+kIntfDataHctl)^=1;
    assert(!present(0,qFrame) && qFrame.queued && gFrontPhys==A);
    reg(kIntf0+kIntfDataHctl)^=1;
#endif
    assert(present(0,qFrame) && dscActive() && lastFlush==dmaFlush(true));
    assert(reg(kCtlBase+kDscActive)==3 && reg(kCtl1+kDscActive)==kPair);
    assert(reg(kDma1+kSrc2Addr)==win::first && reg(kDma1+kSrcXy)==1280);
    dscGranted=true;
    stop();
    releasePair();
    dscGranted=false;
    assert(!gPair.owned && !active() && reg(kCtlBase+kDscActive)==3);
    puts("PASS QHD240 UBWC with link DSC, no encoder writes at flip");
    assert(start(hd) && withCursor());
    connected = false;
    assert(!tiled());
    stop();
    assert(!mapped && !active() && !lock.held);
#ifdef Y700_TM03
    assert(!bwWidth && !bwHz);
    connected = true;
    const auto callsBefore=bwCalls;
    rejectBw = true;
    assert(!start(hd) && !bwWidth && !bwHz && !active() && !lock.held);
    assert(bwCalls == callsBefore+1);
    rejectBw = false;
#endif
    printf("PASS DP UBWC 720p/1080p slots %#x/%#x, guarded copy, cursor, late latch, decoder rollback, QHD/4K linear, disconnect\n",A,B);
}
