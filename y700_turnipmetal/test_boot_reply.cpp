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

int main() {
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
    if (failures) return 1;
    puts("PASS staged flip service: pending boot, failed revert, pause and read-only late retirement");
}
