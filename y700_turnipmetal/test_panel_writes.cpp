// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026 yzddmr6 and contributors
// Origin: yzddmr6/onepluspad-2pro-macos d32ae9fb5a08ebd29ee4ad0a20624d52cf305232, tests/panel_writes.cpp
// TB322FC walks of the staged Y700 engine. --dump lists phase, model us, physical address and value.
#include "panel_model.inc"
#include <cinttypes>
#include <initializer_list>

static_assert(kPanelWidth == 1904 && kPanelHeight == 3040 && kSplashStride == 7616);
static bool dump;

struct PanelWalk : Rig {
    struct Store { uint64_t us, pa; uint32_t value; }; // zero address denotes a barrier
    std::vector<Store> stores;
    size_t previousWrites = 0;

    explicit PanelWalk(int variant = 0) : Rig(variant) {
        hw.onStore = [this](uint64_t pa, uint32_t value) { stores.push_back({hw.nowUs(), pa, value}); };
        hw.onVsyncIrq = [this] { return f.vblank.onVsyncIrq(); };
    }

    void show(Sm8750DpuFlipRequest q) {
        CHECK(f.request(q, true) == kSm8750DpuFlipShown && q.latched);
    }

    bool ordered(std::initializer_list<uint64_t> addresses) const {
        auto next = stores.begin();
        for (uint64_t pa : addresses) {
            while (next != stores.end() && next->pa != pa) ++next;
            if (next == stores.end()) return false;
            ++next;
        }
        return true;
    }

    // Counts and FNV-1a digests from e43bd75fc4dd4b916bb848d6443ad666254efa8d.
    // Encode each field as eight little-endian bytes, including repeated writes at the same time.
    void expect(const char *phase, size_t count, uint64_t digest) {
        uint64_t h = 0xcbf29ce484222325ull;
        size_t observedWrites = 0;
        for (const auto &s : stores) {
            if (s.pa) ++observedWrites;
            if (dump) std::printf("%s %" PRIu64 " %08" PRIx64 " %08x\n", phase, s.us, s.pa, s.value);
            for (uint64_t word : {s.us, s.pa, uint64_t(s.value)})
                for (unsigned i = 0; i < 8; ++i)
                    h = (h ^ ((word >> (8*i)) & 0xff)) * 0x100000001b3ull;
        }
        if (stores.size() != count || h != digest) {
            std::printf("FAIL %s: %zu stores, %#" PRIx64 ", expected %zu, %#" PRIx64 "\n",
                        phase, stores.size(), h, count, digest);
            ++failures;
        }
        // A new direct IRQ write could bypass HostHw without changing the digest.
        const size_t total = dpu.writes.size() + smmu.writes.size();
        if (previousWrites + observedWrites != total) {
            std::printf("FAIL %s: observed %zu of %zu MMIO writes\n", phase, observedWrites, total - previousWrites);
            ++failures;
        }
        previousWrites = total;
        CHECK(!dpu.refusedStores && smmu.onlyBankWrites());
        stores.clear();
    }
};

static void startup() {
    for (unsigned level : {1u, 2u, 3u}) {
        PanelWalk w;
        w.f.cfg.level = level;
        CHECK(w.f.ladder(w.s, w.m, false) && w.f.state == State::off);
        CHECK(!w.hw.liveCookies && !w.f.smmuOn);
        if (level == 1) w.expect("reflush", 53, 0x97f4ff5c334627a7ull);
        if (level == 2) w.expect("shift", 53, 0xec7499ed55292c27ull);
        if (level == 3) w.expect("pattern", 73, 0x404d741748b6c4d6ull);
    }
}

static void nativePanel() {
    PanelWalk w;
    CHECK(w.ready() && w.f.ubwcReady && w.f.cursorReady);
    CHECK(w.f.path.ctl == 0 && w.f.path.count == 2 && w.f.path.flushMask == 3);
    w.expect("enable", 29, 0xcc11017c088fe18dull);

    FakeSurface a(0x8d0000000ull, 7616*3040), b(0x8e0000000ull, 7616*3040);
    FakeSurface arrow(0x8f0000000ull, 64*256), beam(0x8f0100000ull, 64*256);
    auto first = req(&a, 7616), second = req(&b, 7616);
    w.show(first);
    const auto bank = kSmmu + w.smmu.cb();
    const auto left = kMdp + kPipes[0].base + kSrc0Addr, right = kMdp + kPipes[1].base + kSrc0Addr;
    CHECK(w.ordered({bank + sm::kTlbiAll, bank + sm::kTlbSync, left, right, 0, DpuModel::kFlush,
                     0, kMdp + kTopIntrClear}));
    w.expect("first-map", 19, 0x284358cab41c658full);
    w.show(second);
    first.cursor = curReq(&arrow, 200, 300);
    w.show(first);
    auto move = req(nullptr);
    move.keepBase = 1;
    for (auto cursor : {curReq(&arrow, 928, 400), curReq(&beam, 1800, 1200),
                        curReq(&beam, -20, -10), curReq(nullptr, 0, 0)}) {
        move.cursor = cursor;
        w.show(move);
    }
    CHECK(w.f.st.cursorOnlyFlips == 4 && !w.f.cursorCurrent.visible());
    w.expect("cursor", 142, 0xd7da2ff5610b077dull);

    FakeSurface full(0x910000000ull, 23445504);
    auto tiled = req(&full, 7680, y700frame::kUbwc);
    tiled.planes = 1;
    CHECK(w.f.request(tiled, false) == kSm8750DpuFlipFormat && w.stores.empty());
    w.show(tiled);
    CHECK(w.f.st.compressedFlips == 1 && w.f.current.flagsStride == 128);
    w.dpu.regs[kMdp + kPipes[1].base + kUbwcError] = 1;
    w.f.watch();
    CHECK(w.f.st.decodeErrors == 1 && w.f.st.toBoot == 1 && !w.f.current.surface);
    w.expect("ubwc-fallback", 77, 0xd89a2fd6f5438645ull);

    w.f.vblankKeepFrames = 4;
    w.show(second);
    CHECK(w.dpu.en & kVsyncIntf1);
    w.hw.advance(5 * 8333);
    CHECK(!(w.dpu.en & kVsyncIntf1) && !w.f.vblank.enabled);
    w.f.vblankKeepFrames = 0;
    w.dpu.underrunNext = true;
    w.show(first);
    CHECK(w.f.st.underruns == 1);
    w.expect("idle-irq", 78, 0x50ae5d8144ac0b0aull);

    w.dpu.latchNever = true;
    CHECK(w.f.request(second, true) == kSm8750DpuFlipLatch && !second.latched);
    CHECK(w.f.st.latchTimeouts == 1 && w.f.slots.pending >= 0 && a.refs && b.refs);
    w.dpu.latchNever = false;
    w.hw.advance(20000);
    w.hw.irqDead = true;
    w.show(first);
    CHECK(w.f.st.lateLatches == 1 && !w.f.unlatched);
    w.hw.irqDead = false;
    w.expect("late-poll", 43, 0xcf311794acd00d0cull);

    FakeSurface c(0x920000000ull, 7616*3040), d(0x930000000ull, 7616*3040);
    w.show(req(&c, 7616));
    w.show(req(&d, 7616));
    CHECK(w.f.st.evictions == 1 && !full.refs);
    w.expect("eviction", 40, 0xa51e808b26640f1aull);

    w.smmu.faultAfter = 1;
    CHECK(w.f.request(second, true) == kSm8750DpuFlipFault);
    CHECK(w.f.state == State::failed && !w.f.smmuOn && !w.hw.liveCookies);
    CHECK(w.dpu.act(0, kSrc0Addr) == kSplash && w.dpu.act(1, kSrc0Addr) == kSplash);
    // The failed flip and the boot flip each latch before bank restoration.
    CHECK(w.ordered({DpuModel::kFlush, kMdp + kTopIntrClear, left, right, 0, DpuModel::kFlush,
                     0, kMdp + kTopIntrClear, bank + sm::kSctlr}));
    w.expect("flip-fault", 52, 0x17eee7a45d1e9cb9ull);
}

static void addressSplit() {
    PanelWalk w(1); // Existing two-VIG fallback with VIG1 at +3808 instead of SRC_XY.
    CHECK(w.ready() && !w.f.ubwcReady && !w.f.scaleReady);
    FakeSurface a(0x8d0000000ull, 7616*3040);
    w.show(req(&a, 7616));
    CHECK(w.dpu.act(1, kSrc0Addr) == w.dpu.act(0, kSrc0Addr) + 3808);
    w.smmu.faultAfter = 1;
    w.hw.advance(9000);
    CHECK(w.f.fsr() & sm::kFsrFaults);
    w.f.watch();
    CHECK(w.f.state == State::failed && !w.f.smmuOn && !w.hw.liveCookies);
    w.expect("address-watch", 75, 0x071db3b5f22c8f54ull);
}

#ifdef Y700_TM03
static void scalePanel() {
    PanelWalk w;
    CHECK(w.ready() && w.f.scaleReady);
    FakeSurface small(0x8d0000000ull, 6144*2432), tiles(0x8e0000000ull, 15020032);
    FakeSurface glyph(0x8f0000000ull, 64*256);
    auto scaled = req(&small, 6144);
    scaled.width = scaled.sourceWidth = 1524;
    scaled.height = scaled.sourceHeight = 2432;
    scaled.cursor = curReq(&glyph, 928, 400);
    w.show(scaled);
    CHECK(w.dpu.act(1, kSrcXy) == 762 && w.dpu.act(1, kOutXy) == 952);
    auto tiled = req(&tiles, 6144, y700frame::kUbwc);
    tiled.width = tiled.sourceWidth = 1524;
    tiled.height = tiled.sourceHeight = 2432;
    tiled.planes = 1;
    w.show(tiled);
    CHECK(w.f.st.compressedFlips == 1 && w.f.current.flagsStride == 128);
    w.expect("qseed-ubwc", 253, 0x2f325b87f7c24ec8ull);

    w.f.invalidateCleanEpochs();
    w.show(scaled);
    scaled.cursor.op = kSm8750DpuCursorShowDirty;
    w.show(scaled);
    w.show(req(nullptr));
    CHECK(!w.f.current.surface && !w.f.cursorCurrent.visible() && w.f.st.toBoot == 1);
    w.f.revert("end of walk");
    CHECK(!w.f.smmuOn && !w.hw.liveCookies);
    w.expect("wake-boot", 316, 0x97a41e2ef3544a8full);
}
#endif

int main(int argc, char **argv) {
    dump = argc == 2 && !std::strcmp(argv[1], "--dump");
    if (argc != 1 && !dump) return 2;
    startup();
    nativePanel();
    addressSplit();
#ifdef Y700_TM03
    scalePanel();
#endif
    if (failures) return 1;
    std::puts("PASS TB322FC ordered panel stores, SMMU, barriers, IRQ and fault recovery");
}
