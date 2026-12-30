// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// A request can reach the service after a failed revert turned off flips.
#include "panel_model.inc"

struct Endpoint : Rig {
    struct OSSymbol { bool isEqualTo(const OSSymbol *s) const { return this == s; } } symbol;
    const OSSymbol *gSymbol = &symbol;
    using IOLock = bool;
    IOLock held = false, *gLock = &held;
    void IOLockLock(IOLock *l) { CHECK(!*l); *l = true; }
    void IOLockUnlock(IOLock *l) { CHECK(*l); *l = false; }
    struct { void kick() {} } gWatch;
    bool gPanelPaused = false, gServing = false;
    decltype(f) &gFlipper = f;
    using IOReturn = int;
    enum {kIOReturnSuccess, kIOReturnBadArgument};
#include "FlipFunction.inc"

    uint32_t send(Sm8750DpuFlipRequest &r) {
        IOReturn status = -1;
        CHECK(flipFunction(gSymbol, &r, nullptr, &status));
        CHECK(status == kIOReturnSuccess && !held);
        return r.result;
    }
};

#ifdef Y700_TM03
// A fault can disable flips before the old command has drained. No
// producer may be accepted, and no display writes may run until it does.
static void deferredBoot() {
    for (bool wake : {false,true}) {
        FakeSurface old(0x8d0000000ull,7616*3040), small(0x8e0000000ull,6144*2432);
        Endpoint d;
        CHECK(d.ready());
        d.gServing = true;
        auto src = req(&old,7616), next = req(&small,6144), boot = req(nullptr);
        next.width = next.sourceWidth = 1524;
        next.height = next.sourceHeight = 2432;
        CHECK(d.f.request(src,true) == kSm8750DpuFlipShown);
        d.dpu.latchNever = true;
        CHECK(d.f.request(next,true) == kSm8750DpuFlipLatch);
        d.smmu.fault(d.f.current.base,3,2);
        CHECK(d.send(boot) == kSm8750DpuFlipFault && !d.gServing && d.f.bootDeferred);
        const auto writes = d.dpu.writes.size();
        CHECK(d.send(boot) == kSm8750DpuFlipLatch && d.dpu.writes.size() == writes);
        CHECK(d.send(src) == kSm8750DpuFlipOff && old.refs && small.refs);
        d.dpu.latchNever = false;
        d.dpu.frame();
        if (wake) {
            d.gPanelPaused = true;
            CHECK(d.send(boot) == kSm8750DpuFlipPaused && d.dpu.writes.size() == writes);
            d.flipPanelEnd(false);
        }
        auto &route = d.dpu.regs[d.f.path.ctlPa()+kCtlIntfActive];
        const auto saved = route;
        route = ~0u;
        CHECK(d.send(boot) == kSm8750DpuFlipLatch && d.dpu.writes.size() == writes);
        CHECK(old.refs && small.refs && d.f.smmuOn);
        route = saved;
        CHECK(d.send(boot) == kSm8750DpuFlipShown && !d.f.bootDeferred && !d.f.current.surface);
        CHECK(!d.gServing && !d.f.smmuOn && !d.hw.liveCookies && !old.refs && !small.refs);
        for (unsigned i : {0u,1u}) CHECK(d.dpu.act(i,kSrc0Addr) == kSplash);
        const auto done = d.dpu.writes.size();
        CHECK(d.send(boot) == kSm8750DpuFlipShown && d.dpu.writes.size() == done);
        CHECK(d.send(src) == kSm8750DpuFlipOff);
    }
    if (!failures) puts("PASS fault during pending scale switch: deferred boot only after drain and unpause");
}

static void resumeCursor() {
    for (bool tiled : {false, true}) {
        FakeSurface base(0x8d0000000ull, tiled ? 15020032 : 6144*2432);
        FakeSurface first(0x8e0000000ull, 64*256), second(0x8f0000000ull, 64*256);
        Endpoint d;
        CHECK(d.ready() && d.f.cursorReady && d.f.scaleReady);
        d.gServing = true;
        auto frame = req(&base, 6144, tiled ? y700frame::kUbwc : kFourccBgra);
        frame.width = frame.sourceWidth = 1524;
        frame.height = frame.sourceHeight = 2432;
        frame.planes = tiled;
        frame.cursor = curReq(&first, 928, 400);
        CHECK(d.f.request(frame, true) == kSm8750DpuFlipShown);
        const auto bg = d.f.current;
        const int cursor = d.f.cursorSlots.shown;
        CHECK(cursor >= 0 && d.f.cursorCurrent.visible());
        auto move = req(nullptr);
        move.keepBase = true;
        move.cursor = curReq(&second, 1800, 650);
        d.gPanelPaused = true;
        CHECK(d.send(move) == kSm8750DpuFlipPaused);
        d.flipPanelEnd(false);
        // Clock loss invalidates the cached programming. It does not
        // authorize eviction of either surface retained by cold replay.
        CHECK(!d.f.programmedValid && !d.f.cursorProgrammedValid);
        CHECK(d.f.cursorCurrent.visible() && d.f.cursorSlots.shown == cursor && first.refs);
        CHECK(d.f.cursorSlots.victim() != cursor);
        CHECK(d.send(move) == kSm8750DpuFlipShown && move.latched);
        CHECK(d.f.cursorSlots.shown >= 0 && d.f.cursorSlots.shown != cursor);
        CHECK(sameTarget(d.f.current, bg) && d.dpu.act(0,kSrc0Addr) == bg.base);
        CHECK(d.dpu.act(8,kOutXy) == (650u<<16 | 1800u));
        d.gPanelPaused = true;
        d.flipPanelEnd(false);
        move.cursor = curReq(nullptr, 0, 0);
        CHECK(d.send(move) == kSm8750DpuFlipShown && move.latched);
        CHECK(!d.f.cursorCurrent.visible() && d.f.cursorSlots.shown == -1);
        CHECK(d.f.request(frame, true) == kSm8750DpuFlipShown && frame.latched);
        CHECK(sameTarget(d.f.current, bg) && !d.f.fsr());
        d.f.revert("cursor wake cleanup");
        CHECK(!d.hw.liveCookies);
    }
    if (!failures) puts("PASS scaled BGRA/UBWC wake retains cursor mapping through move, hide and reshow");
}
#endif

int main() {
#ifdef Y700_TM03
    resumeCursor();
    deferredBoot();
#endif
    Endpoint d;
    auto boot = req(nullptr);
    CHECK(d.send(boot) == kSm8750DpuFlipShown);
    CHECK(d.ready());
    d.gServing = true;
    FakeSurface a(0x8d0000000ull,7616ull*3040), b(0x8e0000000ull,7616ull*3040);
    auto frame = req(&a,7616);
    FakeSurface glyph(0x8f0000000ull,64ull*256);
    frame.cursor = curReq(&glyph,928,400);
    CHECK(d.send(frame) == kSm8750DpuFlipShown && d.f.current.surface);
    d.dpu.latchNever = true;
    auto next = req(&b,7616);
    CHECK(d.send(next) == kSm8750DpuFlipLatch && d.f.slots.pending >= 0);
    CHECK(d.send(boot) == kSm8750DpuFlipLatch && d.f.current.surface);
    d.dpu.latchNever = false;
    d.dpu.frame();
    CHECK(d.send(boot) == kSm8750DpuFlipShown && !d.f.current.surface);
    CHECK(d.send(frame) == kSm8750DpuFlipShown);
    d.dpu.latchNever = true;
    d.smmu.fault(0x1000,3,2);
    CHECK(d.send(next) == kSm8750DpuFlipFault);
    CHECK(!d.gServing && d.f.state == State::failed && d.f.unlatched && d.f.current.surface);
    const auto writes = d.dpu.writes.size();
    const auto mappings = d.smmu.writes.size();
    CHECK(d.send(boot) == kSm8750DpuFlipLatch && !boot.latched);
    CHECK(d.f.unlatched && d.f.slots.shown >= 0 && a.refs > 0);
    d.gPanelPaused = true;
    d.dpu.latchNever = false;
    d.dpu.frame();
    CHECK(d.send(boot) == kSm8750DpuFlipPaused && d.f.unlatched);
    d.flipPanelEnd(false);
    CHECK(!d.f.programmedValid && d.f.unlatched);
    const auto ctl = d.f.path.ctlPa();
    for (auto reg : {ctl+kCtlFetchActive, ctl+kCtlPipeActive, kMdp+kPipes[0].base+kSrc0Addr,
#ifdef Y700_TM03
                     kMdp+kPipes[0].base+kSrcSize, kMdp+kPipes[1].base+kSrcXy, kMdp+kPipes[1].base+0xa04,
#endif
                     kMdp+kPipes[1].base+kSrcFormat, kMdp+kPipes[1].base+kYStride0,
                     kMdp+kPipes[1].base+kOpMode, kMdp+kPipes[0].base+kMultirect,
                     kMdp+kPipes[0].base+kSrc2Addr, kMdp+kPipes[1].base+kYStride1}) {
        const auto saved = d.dpu.regs[reg];
        d.dpu.regs[reg] = ~0u;
        CHECK(d.send(boot) == kSm8750DpuFlipLatch && d.f.unlatched && d.f.current.surface);
        d.dpu.regs[reg] = saved;
    }
    CHECK(d.send(boot) == kSm8750DpuFlipShown && !d.f.current.surface);
    CHECK(!d.f.programmedValid && !d.f.cursorProgrammedValid);
    CHECK(!d.f.unlatched && d.f.slots.shown < 0 && d.f.slots.pending < 0);
    CHECK(d.send(frame) == kSm8750DpuFlipOff && a.refs > 0);
    CHECK(d.dpu.writes.size() == writes && d.smmu.writes.size() == mappings);
    // The read-only late-retirement behavior above intentionally keeps
    // the former scanout pinned. End the host fixture only after verifying
    // that it did not write the DPU/SMMU or release that ownership early.
    d.letGo();
    CHECK(!d.hw.liveCookies && !d.hw.testBuf.refs && !d.hw.testBuf.md.wired);
    for (const auto *surface : {&a,&b,&glyph})
        CHECK(!surface->refs && !surface->uses && !surface->md.wired && !surface->md.readOnly);
    if (failures) return 1;
    puts("PASS staged flip service: pending boot, failed revert, pause and read-only late retirement");
}
