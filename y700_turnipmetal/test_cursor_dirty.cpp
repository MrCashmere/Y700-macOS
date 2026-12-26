// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// No live display or sysctl. Connect the real staged GOP, unchanged
// forwarding probe, service call and two-mixer DPU model in one process.
#include "Endpoint.inc"
#include "Probe.inc"
#include "GopScale.h"

static_assert(sizeof(Sm8750DpuFlipRequest)==216 && kSm8750DpuFlipVersion==5);
using IOSurface=FakeSurface;
static IOSurface *compressed;
static bool isGlyph(const IOSurface *p) { return p && p->length<=65536; }
static auto ioSurfacePlaneCount(const IOSurface *p) { return unsigned(compressed && p==compressed); }
static auto ioSurfacePixelFormat(const IOSurface *p) { return p==compressed ? kFormatBGRALossless : kFormatBGRA; }
static uint32_t ioSurfaceWidth(const IOSurface *p) { return isGlyph(p) ? 64 : kPanelWidth; }
static uint32_t ioSurfaceHeight(const IOSurface *p) { return isGlyph(p) ? 64 : kPanelHeight; }
static uint32_t ioSurfacePlaneWidth(const IOSurface *p,unsigned) { return ioSurfaceWidth(p); }
static uint32_t ioSurfacePlaneHeight(const IOSurface *p,unsigned) { return ioSurfaceHeight(p); }
static uint64_t ioSurfaceBaseOffset(const IOSurface *) { return 0; }
static uint64_t ioSurfaceBytesPerRow(const IOSurface *p) { return ioSurfaceWidth(p)*4; }
static uint64_t ioSurfacePlaneOffset(const IOSurface *,unsigned) { return 0; }
static uint64_t ioSurfacePlaneBytesPerRow(const IOSurface *p,unsigned) { return ioSurfaceBytesPerRow(p); }
static uint64_t ioSurfacePlaneBytesPerElement(const IOSurface *,unsigned) { return 4; }
static uint64_t ioSurfacePlaneElementWidth(const IOSurface *,unsigned) { return 1; }
static uint64_t ioSurfacePlaneElementHeight(const IOSurface *,unsigned) { return 1; }
static uint32_t ioSurfaceCompressionTypeOfPlane(const IOSurface *,unsigned) { return SurfaceCompressionAgx; }
static uint64_t ioSurfaceAllocSize(const IOSurface *p) { return p->length; }
static void *ioSurfaceMemory(IOSurface *p) { return p; }
#include "Image.inc"

struct OSDictionary {};
struct IOService : Endpoint {
    static OSDictionary *serviceMatching(const char *) { return nullptr; }
    static IOService *copyMatchingService(OSDictionary *) { return nullptr; }
    unsigned op=~0u, calls=0;
    bool refuse=false;
    int callPlatformFunction(const OSSymbol *s,bool,Sm8750DpuFlipRequest *r,void *handoff,void *,void *) {
        ++calls;
        op=r->cursor.op;
        if (refuse) return kIOReturnBadArgument;
        int status=-1;
        CHECK(flipFunction(s,r,handoff,&status) && !held);
        return status;
    }
};
constexpr int kIOReturnSuccess=0;
static uint32_t gFlipLossless=1;
static uint64_t mach_absolute_time() { return 1; }
static void nanoseconds_to_absolutetime(uint64_t ns,uint64_t *p) { *p=ns; }
#define OSSafeReleaseNULL(p) ((p)=nullptr)
#define GOPLOG(...) ((void)0)
#define erhaiTrace(...) ((void)0)

struct Caller {
    IOService *fDpu;
    const Endpoint::OSSymbol *fDpuFlipSymbol;
    bool fHwCursor=true, fLosslessLayoutLogged=false;
    uint64_t fDpuLookupNext=0, fCopies=0, fCopyNs=0, fLosslessFlips=0;
    bool fFrameCovered=false, fDamageMode=true, fDamageAuditOff=false, fUnfinished=false, fFlipMode=true;
    PanelState fPanel{};
    Pipeline pipe{};
    Sm8750DpuFlipRequest response{};
    uint32_t serial=0;

    explicit Caller(IOService &s) : fDpu(&s),fDpuFlipSymbol(s.gSymbol) {}
    bool fBootPending=false, retryPending=false, fBootScaled=false, fPanelRejected=false;
    IOSurface *fFlippedSurface=nullptr;
    BaseGeometry fFlippedGeometry{};
    struct { unsigned v_width=kPanelWidth, v_height=kPanelHeight; } fVideo;
    unsigned released=0;
    struct Completion {
        unsigned signals=0;
        void interruptOccurred(void *,void *,unsigned) { ++signals; }
    } done;
    Completion *fJobDone=&done;
    void setFlippedSurface(IOSurface *s, const BaseGeometry &geometry) {
        if (!s) { CHECK(fFlippedSurface); ++released; }
        fFlippedSurface=s;
        fFlippedGeometry=geometry;
    }
    void updatePanelRetry(const Job &,bool pending) { retryPending=pending; }
    bool waitFrame(const Job &j,uint32_t &) {
        CHECK(j.refresh && j.base==fFlippedSurface);
        return true;
    }
    bool compose(const Plan &p,const Job &j,IOSurface *s,IOSurface *glyph,const Overlay &,Rect,bool *saved) {
        CHECK(p.full && p.bootBack && j.base==s && s==fFlippedSurface && !glyph);
        CHECK(y700Image(s).layout==y700frame::Layout::linear);
        *saved=true;
        return false;
    }
#include "CursorBoot.inc"
    bool submit(IOSurface *surface,Sm8750DpuFlipRequest *request,bool producerComplete,const BaseGeometry *geometry,
                bool keepBase,IOSurface *cursorSurface,const Overlay *cursorOverlay,const Rect *cursorOnPanel)
#include "SendCursor.inc"

    Job job(unsigned mask,IOSurface *base,IOSurface *glyph,int x=928) {
        SwapLayers change{};
        change.mask=mask;
        if (mask&1) change.surface[0]=base;
        if (mask&2) change.surface[1]=glyph;
        change.x1=x;
        change.y1=400;
        y700_cursor_layers(this,change,++serial);
        LayerChange refs{};
        return pipe.swapJob(change,false,0,true,&refs);
    }
    bool frame(const Job &job,bool covered=true) {
        const auto whole=panelRect(kPanelWidth,kPanelHeight);
        const BaseGeometry geometry{whole,whole};
        auto *base=static_cast<IOSurface *>(const_cast<void *>(job.base));
        auto *cursor=static_cast<IOSurface *>(const_cast<void *>(job.overlay));
        const Overlay o{cursor!=nullptr,job.x1,job.y1,{0,0,64,64}};
        const auto onPanel=overlayOnPanel(o,kPanelWidth,kPanelHeight);
        const bool scaled=false,fullDue=false,retry=fUnfinished;
#include "FrameCursor.inc"
    }
};

extern "C" void noteLayers(void *,const SwapLayers &,uint32_t) {}
extern "C" bool dpuFlip(void *owner,void *base,Sm8750DpuFlipRequest *r,bool complete,const BaseGeometry *geometry,
                        bool keep,void *cursor,const Overlay *o,const Rect *panel) {
    return static_cast<Caller *>(owner)->submit(static_cast<IOSurface *>(base),r,complete,geometry,keep,
                                               static_cast<IOSurface *>(cursor),o,panel);
}

static void status(unsigned layer,unsigned show,unsigned hide,unsigned dpu,unsigned shown,unsigned hidden,
                   unsigned failed,unsigned latched,unsigned boot=0,unsigned bootfail=0) {
    sysctl_req request{};
    auto *oid=registered[1];
    CHECK(oid && !oid->oid_handler(oid,nullptr,0,&request));
    char expected[256];
    const auto n=snprintf(expected,sizeof expected,
         "layer %u show %u hide %u dpu %u shown %u hidden %u failed %u latched %u boot %u bootfail %u",
         layer,show,hide,dpu,shown,hidden,failed,latched,boot,bootfail);
    CHECK(n>0 && request.length==size_t(n+1) && !strcmp(request.line,expected));
    CHECK(layer<=2 && dpu<=2);
}

static void checkFlush(IOService &s,uint32_t mask) {
    unsigned count=0;
    for (auto [addr,value] : s.dpu.writes)
        if (addr==DpuModel::kFlush && value) { CHECK(value==mask); ++count; }
    CHECK(count==1);
    const auto &events=s.hw.cleanEvents;
    const auto flush=std::find(events.begin(),events.end(),"flush");
    CHECK(flush!=events.end() && flush!=events.begin() && flush[-1]=="barrier");
    CHECK(std::find(events.begin(),flush,"clean")!=flush);
}

static void paired(bool tiled) {
    const auto image=y700frame::native(kPanelWidth,kPanelHeight);
    FakeSurface base(0x8d0000000ull,tiled ? image.bytes : 7616ull*3040), next(0x8e0000000ull,7616ull*3040);
    FakeSurface glyph(0x8f0000000ull,64*256), other(0x8f0400000ull,64*256);
    compressed=tiled ? &base : nullptr;
    IOService d;
    CHECK(d.ready() && d.f.cursorReady && d.f.path.count==2);
    d.gServing=true;
    d.hw.traceClean=true;
    Caller g(d);
    CHECK(g.frame(g.job(3,&base,&glyph)) && g.response.latched);
    CHECK(g.response.cursor.op==2 && d.op==3 && bool(d.f.current.flagsStride)==tiled);
    status(2,1,0,2,1,0,0,1);
    const auto count=d.dpu.flushWrites;
    const auto cleans=d.f.st.cursorCleans, maps=d.f.st.cursorMaps;
    CHECK(g.frame(g.job(1,&base,nullptr)) && !g.response.latched && d.op==2);
    CHECK(d.dpu.flushWrites==count && d.f.st.cursorCleans==cleans+1);
    status(2,1,0,2,2,0,0,1);
    d.dpu.writes.clear();
    d.hw.cleanEvents.clear();
    CHECK(g.frame(g.job(3,&base,&glyph)) && g.response.latched);
    CHECK(d.op==3 && g.response.cursor.op==2 && d.dpu.flushWrites==count+1);
    CHECK(d.f.st.cursorCleans==cleans+2 && d.f.st.cursorMaps==maps);
    CHECK(!d.f.cursorProgrammed.dirtyPixels && !d.f.cursorCurrent.dirtyPixels);
    CHECK(d.dpu.rd(kMdp+kPipes[8].base+kOutXy)==(400u<<16 | 928));
    CHECK(!d.dpu.rd(kMdp+kPipes[9].base+kSrc0Addr));
    checkFlush(d,cursor::kFlushBit[0]);
    status(2,2,0,2,3,0,0,2);
    CHECK(g.frame(g.job(1,&base,nullptr)) && !g.response.latched && d.op==2);
    CHECK(g.frame(g.job(2,nullptr,&glyph)) && g.response.latched && d.op==2 && g.response.keepBase);
    CHECK(d.f.st.cursorOnlyFlips==1);
    status(2,3,0,2,5,0,0,3);
    auto cursorChange=g.job(2,nullptr,&glyph);
    auto frame=g.job(1,&next,nullptr);
    auto merged=mergeJobs(cursorChange,frame);
    CHECK(merged.overlayChanged && merged.kind==Job::kFull);
    d.dpu.writes.clear();
    d.hw.cleanEvents.clear();
    CHECK(g.frame(merged) && g.response.latched && d.op==3 && !g.response.keepBase);
    checkFlush(d,d.f.path.flushMask|cursor::kFlushBit[0]);
    status(2,4,0,2,6,0,0,4);
    d.hw.failCleanBytes=64*256;
    const auto before=d.dpu.flushWrites;
    CHECK(!g.frame(g.job(3,&next,&glyph)) && g.response.result==kSm8750DpuFlipClean);
    CHECK(d.op==3 && g.response.cursor.op==2 && !g.response.latched && d.dpu.flushWrites==before);
    status(2,5,0,2,6,0,1,4);
    d.hw.failCleanBytes=0;
    d.refuse=true;
    CHECK(!g.frame(g.job(3,&next,&glyph)) && d.op==3 && g.response.cursor.op==2);
    d.refuse=false;
    d.gPanelPaused=true;
    CHECK(!g.frame(g.job(3,&next,&glyph)) && g.response.result==kSm8750DpuFlipPaused);
    CHECK(d.dpu.flushWrites==before && !g.response.latched);
    d.flipPanelEnd(false);
    status(2,7,0,2,6,0,3,4);
    CHECK(g.frame(g.job(3,&next,&other)) && g.response.latched && d.op==3);
    CHECK(g.frame(g.job(3,&next,&other,2000)) && g.response.latched && d.op==1);
    CHECK(g.frame(g.job(3,&next,nullptr)) && !g.response.latched && d.op==1);
    status(1,9,1,1,7,2,3,6);
    d.dpu.latchNever=true;
    CHECK(!g.frame(g.job(3,&next,&glyph)) && g.response.result==kSm8750DpuFlipLatch);
    CHECK(!g.response.latched && d.f.cursorSlots.pending>=0 && d.f.unlatched);
    status(2,10,1,1,7,2,4,6);
    d.dpu.latchNever=false;
    d.dpu.frame();
    CHECK(g.frame(g.job(1,&next,nullptr)) && !g.response.latched && d.op==2);
    CHECK(!d.f.unlatched && d.f.cursorSlots.pending<0);
    status(2,10,1,2,8,2,4,6);
    auto &r=g.response;
    CHECK(y700_cursor_flip(&g,nullptr,&r,false,nullptr,false,nullptr,nullptr,nullptr));
    CHECK(d.op==1 && r.latched && !d.f.current.surface && !d.f.cursorCurrent.visible());
    status(2,10,1,1,8,3,4,7,1);
    g.fDpu=nullptr;
    CHECK(!g.frame(g.job(3,&next,&glyph)));
    status(2,11,1,1,8,3,5,7,1);
    g.fDpu=&d;
    CHECK(g.frame(g.job(3,&base,&glyph)) && g.response.latched);
    const auto shown=d.f.cursorSlots.shown;
    d.dpu.latchNever=true;
    auto redraw=g.job(3,&base,&glyph);
    CHECK(!g.frame(redraw) && !g.response.latched && d.op==3);
    CHECK(shown>=0 && d.f.cursorSlots.pending==shown && glyph.refs && d.f.unlatched);
    CHECK(!g.retireToBoot(redraw,r,!tiled) && d.op==1 && g.fBootPending && g.retryPending);
    CHECK(g.fPanel.flipped && g.fFlippedSurface==&base && !g.released && g.done.signals==1);
    d.gPanelPaused=true;
    d.dpu.latchNever=false;
    d.dpu.frame();
    CHECK(!g.retireToBoot(redraw,r,false) && g.fBootPending && g.done.signals==1);
    CHECK(!g.released && g.fPanel.flipped && base.refs && glyph.refs);
    d.flipPanelEnd(false);
    CHECK(g.retireToBoot(redraw,r,false) && !g.fBootPending && !g.retryPending && g.released==1);
    CHECK(!g.fFlippedSurface);
    CHECK(!g.fPanel.flipped && !d.f.unlatched && !d.f.current.surface && !d.f.cursorCurrent.visible());
    status(2,13,1,1,9,4,6,9,2,2);
    CHECK(!d.dpu.refusedStores);
    d.f.revert("host test complete");
    CHECK(!d.hw.liveCookies && !glyph.refs && !other.refs && !base.refs && !next.refs);
}

static void consumer() {
    FakeSurface base(0x8d0000000ull,7616ull*3040), glyph(0x8f0000000ull,64*256);
    IOService d;
    CHECK(d.ready());
    d.gServing=true;
    auto q=req(&base,7616);
    q.cursor=curReq(&glyph,928,400);
    CHECK(d.send(q)==kSm8750DpuFlipShown && q.latched);
    CHECK(d.send(q)==kSm8750DpuFlipShown && !q.latched);
    const auto count=d.dpu.flushWrites;
    q.cursor.op=3;
    const auto result=d.send(q);
    std::printf("same-position op 3 result %u latched %u flush delta %u\n",result,q.latched,d.dpu.flushWrites-count);
    CHECK(result==kSm8750DpuFlipShown && q.latched && d.dpu.flushWrites==count+1);
    q.cursor.op=2;
    CHECK(d.send(q)==kSm8750DpuFlipShown && !q.latched);
    q.cursor.op=0;
    CHECK(d.send(q)==kSm8750DpuFlipShown && !q.latched);
    const auto stable=d.dpu.flushWrites;
    q.cursor.op=3;
    auto bad=q;
    bad.cursor.memory=nullptr;
    CHECK(d.send(bad)==kSm8750DpuFlipMemory);
    bad=q;
    bad.cursor.rowBytes=3;
    CHECK(d.send(bad)==kSm8750DpuFlipStride);
    bad=q;
    bad.cursor.glyphW=65;
    CHECK(d.send(bad)==kSm8750DpuFlipSize);
    for (uint32_t invalid : {4u,~0u}) {
        bad=q; bad.cursor.op=invalid;
        CHECK(d.send(bad)==kSm8750DpuFlipFormat);
    }
    CHECK(d.dpu.flushWrites==stable);
    auto boot=req(nullptr);
    CHECK(d.send(boot)==kSm8750DpuFlipShown);
    d.f.revert("host test complete");
    CHECK(!d.hw.liveCookies);
}

int main(int argc,char **argv) {
    assert(argc==2);
    sysctl_oid original{};
    y700_cursor_register(&original);
    if (!strcmp(argv[1],"consumer")) consumer();
    else paired(!strcmp(argv[1],"ubwc"));
    if (failures) return 1;
    std::printf("PASS %s staged V5 cursor refresh, exact latch and probe contract\n",argv[1]);
}
