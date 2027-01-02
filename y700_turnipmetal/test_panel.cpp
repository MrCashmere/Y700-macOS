// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Use I's actual flip engine and a model of the CTL, timing and memory path.
#include "panel_model.inc"

// These host-only scenes deliberately leave scanout/cache mappings alive
// through their final assertions. Release them via the model's normal
// eviction path before the backing FakeSurfaces leave scope. Returning
// to the boot image alone does not evict the retained cache.
static void releasePanelFixture(Rig &rig) {
    rig.letGo();
    CHECK(!rig.hw.liveCookies);
    CHECK(!rig.hw.testBuf.refs && !rig.hw.testBuf.md.wired);
}

static void checkSurfaceReleased(const FakeSurface &surface) {
    CHECK(!surface.refs && !surface.uses && !surface.md.wired && !surface.md.readOnly);
}
#include "test_scale_panel.inc"
#ifdef Y700_TM03
#include "test_scale_gop.inc"
#endif

static_assert(kPanelVspGpio == 72 && kPanelVsnGpio == 73 && kPanelResetGpio == 98);
static_assert(kDscBpc == 10 && kSliceWidth == 476 && kPanelOnCount == 37);
static_assert(kPanelWidth == 1904 && kPanelHeight == 3040 && kSplashStride == 7616);
static_assert(kRenderMaxWidth == 2560 && kRenderMaxHeight == 4096 && kSmmuSlotBytes == (64u << 20));
static_assert(sizeof(kModes) / sizeof(kModes[0]) == 5 && kModes[0].hz == 120 &&
              kModes[1].hz == 165 && kModes[2].hz == 144 && kModes[3].hz == 90 && kModes[4].hz == 60);

// S130 9a53ab9d: exercise the local FC flipper, not the donor panel.
static void testVsyncTimestampAtomic() {
    Rig r;
    FakeSurface a(0x8d0000000ull,7616ull*3040), b(0x8e0000000ull,7616ull*3040);
    CHECK(r.ready());
    auto q=req(&a,7616);
    CHECK(r.f.request(q)==kSm8750DpuFlipShown && q.latched && q.latchSeq && q.latchTimeAbs);
    uint64_t seq=0, ts=0;
    r.hw.onVsyncIrq=[&] {
        seq=r.hw.vsyncSeq; ts=r.hw.vsyncAbs;
        r.hw.injectVsyncRace=true;
        return false;
    };
    q=req(&b,7616);
    CHECK(r.f.request(q)==kSm8750DpuFlipShown && q.latched);
    CHECK(seq && ts && q.latchSeq==seq && q.latchTimeAbs==ts);
    CHECK(r.hw.vsyncSeq==seq+1 && r.hw.vsyncAbs==ts+8333*24);
    CHECK(!r.hw.injectVsyncRace && !r.hw.deferredVsyncRace && !r.hw.intrLockDepth);
    r.hw.onVsyncIrq={};
    releasePanelFixture(r);
    checkSurfaceReleased(a);
    checkSurfaceReleased(b);
    if (!failures) puts("PASS FC panel latch pairs seq and timestamp with deferred vsync IRQ");
}

int main() {
    testVsyncTimestampAtomic();
    if (failures) return 1;
    const auto image = y700frame::native(1904, 3040);
#ifdef Y700_TM03
    testPanelScale();
    panel_flow::exercise();
    if (failures) return 1;
    // A status bus failure must neither acknowledge a real error on the
    // other half nor permanently poison compression for future requests.
    for (unsigned lane : {0u,1u}) for (bool watch : {false,true}) for (bool fault : {false,true}) {
        Rig p;
        FakeSurface surface(0x8d0000000ull,image.bytes);
        auto frame=req(&surface,image.pitch,y700frame::kUbwc);
        frame.planes=1;
        CHECK(p.ready() && p.f.request(frame,true)==kSm8750DpuFlipShown);
        const auto shown=p.f.slots.shown;
        const auto writes=p.dpu.writes.size();
        const auto lost=kMdp+kPipes[lane].base+kUbwcError;
        const auto peer=kMdp+kPipes[lane^1].base+kUbwcError;
        p.dpu.regs[lost]=UINT32_MAX;
        p.dpu.regs[peer]=unsigned(fault);
        if (watch) p.f.watch();
        else CHECK(p.f.request(frame,true)==kSm8750DpuFlipLatch && !frame.latched);
        CHECK(!p.f.st.decodeErrors && p.f.slots.shown==shown && p.f.current.flagsStride);
        CHECK(p.dpu.writes.size()==writes && p.dpu.regs[lost]==UINT32_MAX && p.dpu.regs[peer]==unsigned(fault));
        p.dpu.regs[lost]=0;
        if (fault) {
            p.f.watch();
            CHECK(p.f.st.decodeErrors==1 && p.f.slots.shown<0 && !p.f.current.surface);
        } else {
            CHECK(p.f.request(frame,true)==kSm8750DpuFlipShown && p.f.slots.shown==shown);
            CHECK(!p.f.st.decodeErrors && p.dpu.writes.size()==writes);
        }
        releasePanelFixture(p);
        checkSurfaceReleased(surface);
    }
    if (failures) return 1;
    puts("PASS panel UBWC eight transient VIG status faults, peer errors preserved on flip and watch");
#endif
    CHECK(image.tiled() && image.flagsPitch == 128 && image.flagsBytes == 98304);
    CHECK(image.pitch == 7680 && image.bytes == 23445504);
    constexpr uint32_t off = 4096;
    FakeSurface a(0x8d0000000ull, image.bytes + off), b(0x8e0000000ull, 7616ull*3040);
    Rig r;
    if (!r.ready()) {
        releasePanelFixture(r);
        checkSurfaceReleased(a);
        checkSurfaceReleased(b);
        return 2;
    }
    CHECK(r.f.ubwcReady && r.f.path.count == 2 && r.f.path.flushMask == 3);
    auto q = req(&a, image.pitch, y700frame::kUbwc);
    q.planes = 1;
    q.offset = off;
    CHECK(r.f.request(q) == kSm8750DpuFlipFormat);
    auto bad = q;
    bad.offset++;
    CHECK(r.f.request(bad, true) == kSm8750DpuFlipAlign);
    bad = q;
    bad.rowBytes = 7616;
    CHECK(r.f.request(bad, true) == kSm8750DpuFlipStride);
    bad = q;
    bad.sourceX = 1;
    CHECK(r.f.request(bad, true) == kSm8750DpuFlipSize);
    bad = q;
    bad.planes = 2;
    CHECK(r.f.request(bad, true) == kSm8750DpuFlipPlanes);
    --a.length;
    CHECK(r.f.request(q, true) == kSm8750DpuFlipSize);
    ++a.length;
    CHECK(r.f.request(q, true) == kSm8750DpuFlipShown && q.latched);
    if (r.f.slots.shown < 0) {
        releasePanelFixture(r);
        checkSurfaceReleased(a);
        checkSurfaceReleased(b);
        return 3;
    }
    const uint32_t meta = sm::slotIova(r.f.slots.shown) + off;
    for (unsigned i = 0; i != 2; ++i) {
        CHECK(r.dpu.act(i,kSrcXy) == i*952 && r.dpu.act(i,kOutXy) == i*952);
        CHECK(r.dpu.act(i,kSrc2Addr) == meta && r.dpu.act(i,kYStride1) == image.flagsPitch);
        CHECK(r.dpu.act(i,kSrc0Addr) == meta+image.flagsBytes && r.dpu.act(i,kYStride0) == image.pitch);
        CHECK((r.dpu.act(i,kSrcFormat) & ubwc::kFormatFrameMask) == ubwc::kFormatFrameUbwc);
        CHECK(r.dpu.act(i,kOpMode) & ubwc::kOpModeDecompress);
        for (auto word : ubwc::kPipeWords) CHECK(r.dpu.act(i,word.offset) == word.value);
    }
    for (auto word : ubwc::kMdssWords) CHECK(r.dpu.rd(kMdss+word.offset) == word.value);
    for (uint32_t i : {0u, uint32_t(image.flagsBytes-1), uint32_t(image.flagsBytes), uint32_t(image.bytes-1)}) {
        uint64_t pa = 0;
        CHECK(r.smmu.translate(meta+i,&pa) && pa == a.pages[(off+i)/4096] + (i%4096));
    }
    CHECK(r.f.request(q,true) == kSm8750DpuFlipShown && !q.latched);
    // One DMA4 spans both mixers even when the glyph straddles x=952.
    FakeSurface glyph(0x8f0000000ull, 64ull*256);
    auto move = req(nullptr);
    move.keepBase = 1;
    move.cursor = curReq(&glyph,928,400);
    CHECK(r.f.cursorReady && r.f.request(move,true) == kSm8750DpuFlipShown && move.latched);
    CHECK(r.dpu.rd(kMdp+kPipes[8].base+kOutXy) == (400u<<16 | 928));
    CHECK(r.dpu.rd(kMdp+kPipes[8].base+kOutSize) == (64u<<16 | 64));
    CHECK(r.dpu.rd(kMdp+kPipes[9].base+kSrc0Addr) == 0);
    CHECK(r.f.current.flagsStride == 128 && r.f.st.compressedFlips == 1);
    move.cursor = curReq(nullptr,0,0);
    CHECK(r.f.request(move,true) == kSm8750DpuFlipShown && move.latched);
    auto plain = req(&b,7616);
    CHECK(r.f.request(plain,true) == kSm8750DpuFlipShown && plain.latched);
    for (unsigned i = 0; i != 2; ++i) {
        CHECK(!r.dpu.act(i,kSrc2Addr) && !r.dpu.act(i,kYStride1));
        CHECK(!r.dpu.act(i,kOpMode) && !(r.dpu.act(i,kSrcFormat) & ubwc::kFormatFrameMask));
        CHECK(r.dpu.act(i,kUnpack) == 0x03020001 && r.dpu.act(i,kYStride0) == 7616);
    }
    r.dpu.latchNever = true;
    CHECK(r.f.request(q,true) == kSm8750DpuFlipLatch);
    CHECK(!r.f.current.flagsStride && r.f.slots.pending >= 0);
    r.dpu.latchNever = false;
    r.dpu.frame();
    CHECK(r.f.request(q,true) == kSm8750DpuFlipShown);
    r.dpu.regs[kMdp+kPipes[1].base+kUbwcError] = 1;
    CHECK(r.f.request(q,true) == kSm8750DpuFlipFormat && r.f.st.decodeErrors == 1);
    CHECK(!r.f.current.surface && !r.f.current.flagsStride && r.f.slots.shown < 0);
    Rig idle;
    CHECK(idle.ready() && idle.f.request(q,true) == kSm8750DpuFlipShown);
    idle.dpu.regs[kMdp+kPipes[0].base+kUbwcError] = 1;
    idle.f.watch();
    CHECK(!idle.f.current.surface && idle.f.slots.shown < 0 && idle.f.st.decodeErrors == 1);
    CHECK(r.f.request(plain,true) == kSm8750DpuFlipShown);
    CHECK(!r.dpu.refusedStores);
    auto boot = req(nullptr);
    CHECK(r.f.request(boot) == kSm8750DpuFlipShown);
    Rig shifted(1);
    CHECK(shifted.ready() && !shifted.f.ubwcReady);
    CHECK(shifted.f.request(q,true) == kSm8750DpuFlipFormat);
    releasePanelFixture(shifted);
    releasePanelFixture(idle);
    releasePanelFixture(r);
    checkSurfaceReleased(a);
    checkSurfaceReleased(b);
    checkSurfaceReleased(glyph);
    if (failures) return 1;
    puts("PASS TB322FC VIG0/1 shared UBWC, layout bounds, SMMU endpoints, late latch, linear restore and decoder fallback");
}
