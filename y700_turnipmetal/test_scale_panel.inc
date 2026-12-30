// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#ifdef Y700_TM03
static void testPanelScale() {
    constexpr uint32_t pitch = 6144, tight = 6096, off = 4096, dst = 3040u<<16 | 952;
    const auto native = y700frame::native(1904,3040);
    const auto agx = y700frame::classify({off,1524,2432,tight,4,1,SurfaceCompressionAgx,1,off+15020032});
    CHECK(agx.tiled() && agx.offset == off && agx.pitch == pitch && agx.flagsPitch == 128);
    CHECK(agx.flagsBytes == 77824 && agx.bytes == 15020032);
    FakeSurface a(0x8d0000000ull,pitch*2432), b(0x8e0000000ull,pitch*2432);
    FakeSurface packed(0x8f0000000ull,tight*2432), tiles(0x900000000ull,off+agx.bytes);
    FakeSurface linear(0x910000000ull,7616*3040), full(0x920000000ull,native.bytes);
    auto frame = [](FakeSurface &s, uint32_t row, uint32_t w=1524, uint32_t h=2432) {
        auto q = req(&s,row);
        q.width = q.sourceWidth = w;
        q.height = q.sourceHeight = h;
        return q;
    };
    auto scaled = frame(a,pitch), next = frame(b,pitch), compact = frame(packed,tight);
    auto small = frame(tiles,agx.pitch), compressed = req(&full,native.pitch,y700frame::kUbwc);
    small.format = y700frame::kUbwc;
    small.offset = off;
    small.planes = compressed.planes = 1;
    auto plain = req(&linear,7616), boot = req(nullptr);
    auto pipe = [](unsigned i) { return kMdp+kPipes[i].base; };
    auto refuse = [](Rig &p, Sm8750DpuFlipRequest q, uint32_t reason=kSm8750DpuFlipSize, bool complete=true) {
        const auto writes = p.dpu.writes.size(), maps = p.smmu.writes.size();
        const auto shown = p.f.slots.shown;
        const auto current = p.f.current;
        const auto result = p.f.request(q,complete);
        if (result != reason) std::printf("source %ux%u at %u,%u in %llux%llu row %llu returned %u, expected %u\n",
            q.sourceWidth,q.sourceHeight,q.sourceX,q.sourceY,
            (unsigned long long)q.width,(unsigned long long)q.height,(unsigned long long)q.rowBytes,result,reason);
        CHECK(result == reason && !q.latched);
        CHECK(p.dpu.writes.size() == writes && p.smmu.writes.size() == maps);
        CHECK(sameTarget(p.f.current,current) && p.f.slots.shown == shown && p.f.slots.pending < 0 && !p.f.unlatched);
    };

    Rig r;
    // Distinguish exact restore from clearing the disabled scaler.
    for (unsigned i : {0u,1u}) r.dpu.regs[pipe(i)+0xa20] = 0x02040204+i;
    auto saved = r.dpu.regs;
    CHECK(r.ready() && r.f.scaleReady && r.f.ubwcReady);
    CHECK(r.f.path.count == 2 && r.f.path.flushMask == 3);
    auto verify = [&](const Sm8750DpuFlipRequest &q) {
        const bool zoom = q.sourceWidth && (q.sourceWidth != kPanelWidth || q.sourceHeight != kPanelHeight);
        const bool tiled = q.format == y700frame::kUbwc;
        const auto &image = zoom ? agx : native;
        const int slot = r.f.slots.shown;
        CHECK((slot >= 0) == bool(q.surface) && r.f.current.surface == bool(q.surface));
        if (q.surface) CHECK(unsigned(slot) < sm::kSlots && r.f.slots.slot[slot].key == q.surface);
        const uint32_t base = q.surface ? sm::slotIova(slot)+uint32_t(q.offset) : uint32_t(kSplash);
        const uint32_t pixels = base+(tiled ? uint32_t(image.flagsBytes) : 0);
        const uint32_t stride = q.surface ? uint32_t(q.rowBytes) : kSplashStride;
        const uint32_t w = zoom ? q.sourceWidth/2 : 952, h = zoom ? q.sourceHeight : 3040;
        const uint32_t format = q.surface ? 0x000236ffu : 0x000237ffu;
        const auto &t = r.f.current;
        CHECK(t.base == pixels && t.stride == stride && t.sourceWidth == 2*w && t.sourceHeight == h);
        CHECK(t.flags == (tiled ? base : 0) && t.flagsStride == (tiled ? image.flagsPitch : 0));
        uint64_t bytes = 0;
        for (unsigned i : {0u,1u}) {
            auto reg = [&](uint32_t addr) { return r.dpu.rd(pipe(i)+addr); };
            CHECK(r.dpu.act(i,kSrc0Addr) == pixels && r.dpu.act(i,kYStride0) == stride);
            CHECK(r.dpu.act(i,kSrc2Addr) == t.flags && r.dpu.act(i,kYStride1) == t.flagsStride);
            CHECK(r.dpu.act(i,kSrcXy) == i*w && r.dpu.act(i,kSrcSize) == (h<<16 | w));
            CHECK(r.dpu.act(i,kOutXy) == i*952 && r.dpu.act(i,kOutSize) == dst);
            CHECK(r.dpu.act(i,kOpMode) == ((zoom ? 1u<<31 : 0) | (tiled ? ubwc::kOpModeDecompress : 0)));
            CHECK(r.dpu.act(i,kSrcFormat) == (format | (tiled ? ubwc::kFormatFrameUbwc : 0)));
            CHECK(r.dpu.act(i,kUnpack) == (tiled ? 0x03010002u : 0x03020001u));
            if (!zoom) {
                for (auto addr : scale::kRegs)
                    if (addr != kOpMode) CHECK(reg(addr) == saved[pipe(i)+addr]);
                continue;
            }

            // Rig exposes QSEED shadow words. Advance a single Q21 phase across x=952.
            CHECK(reg(0xa00) == scale::kQseed4Version && reg(0xa04) == scale::kOpModeSeparableOpaque);
            constexpr uint32_t unit = 1u<<21;
            const uint32_t dx = uint32_t(2ull*w*unit/1904), dy = uint32_t(uint64_t(h)*unit/3040);
            const uint32_t phaseX = (dx+unit)/2 + 0x4000, phaseY = (dy+unit)/2 + 0x4000;
            for (unsigned c : {0u,8u}) {
                CHECK(reg(0xa10+c) == dx && reg(0xa14+c) == dy);
                CHECK(reg(0xa90+c) == (phaseX+i*952*dx) % unit && reg(0xa94+c) == phaseY);
            }
            CHECK(reg(0xa20) == (i ? 0x020c020cu : 0x02060206u) && reg(0xa48) == dst);
            const auto fetch = reg(0xa40);
            CHECK(fetch == (h<<16 | (w+6)) && reg(0xa44) == fetch);
            for (unsigned ext : {0x100u,0x110u,0x120u})
                CHECK(reg(ext) == (i ? 6u<<8 : 6u<<24) && !reg(ext+4) && reg(ext+8) == fetch);
            CHECK(reg(scale::kLutCtrl) == scale::kLutSwap);
            for (unsigned j=0; j<scale::kSepLutWords; ++j) CHECK(reg(0xb00+4*j) == scale::kSepLut[0][j]);
            bytes += 4ull*(fetch & 0xffff)*(fetch >> 16);
        }
        if (zoom) {
            // Budget both seam extensions and metadata at the fastest panel mode.
            if (tiled) bytes += image.flagsBytes;
            CHECK(bytes*kModes[1].hz <= uint64_t(kSplashStride)*kPanelHeight*165);
        }
        if (!q.surface) return;
        const auto &pages = static_cast<const FakeSurface *>(q.surface)->pages;
        auto pa = [&](uint32_t n) { return pages[n/4096]+n%4096; };
        if (tiled) {
            for (auto n : {0u,uint32_t(image.flagsBytes-1),uint32_t(image.flagsBytes),uint32_t(image.bytes-1)}) {
                uint64_t actual = 0;
                CHECK(r.smmu.translate(base+n,&actual) && actual == pa(uint32_t(q.offset)+n));
            }
        } else {
            const auto last = (h-1)*stride;
            CHECK(r.dpu.lastFetch == std::vector<uint64_t>({pa(0),pa(last+w*4-1),pa(w*4),pa(last+w*8-1)}));
        }
    };
    auto show = [&](Sm8750DpuFlipRequest &q) {
        const auto flushes = r.dpu.flushWrites;
        CHECK(r.f.request(q,true) == kSm8750DpuFlipShown && q.latched);
        CHECK(r.dpu.flushWrites == flushes+1 && !r.dpu.pendingFlush && r.f.slots.pending < 0);
        CHECK(!r.f.fsr() && !r.f.st.underruns && !r.dpu.refusedStores);
        if (!failures) verify(q);
    };

    // An unfinished producer must not enter either linear scaling path.
    refuse(r,scaled,kSm8750DpuFlipSize,false);
    refuse(r,compact,kSm8750DpuFlipSize,false);
    // Alternate surfaces on consecutive 165 Hz frame starts.
    const auto start = r.hw.nowUs();
    for (unsigned n=1; n<=4; ++n) {
        const auto due = start+n*1000000/kModes[1].hz;
        r.hw.nextFrame = due;
        show(n%2 ? scaled : next);
        if (failures) {
            releasePanelFixture(r);
            checkSurfaceReleased(a);
            checkSurfaceReleased(b);
            return;
        }
        CHECK(r.hw.nowUs() == due);
    }
    show(compact);
    refuse(r,small,kSm8750DpuFlipFormat,false);
    --tiles.length;
    refuse(r,small);
    ++tiles.length;
    auto bad = small;
    bad.rowBytes = tight;
    refuse(r,bad,kSm8750DpuFlipStride);
    show(small);
    show(scaled);
    show(plain);
    show(scaled);
    show(compressed);
    show(scaled);
    show(small);
    show(boot);

    // All negative geometries have enough backing, including the padded crop cases.
    FakeSurface large(0x930000000ull,7680*3042);
    auto half = frame(large,3840,952,1520);
    // Successive frame starts, including tight/padded rows and same-size
    // decoder changes. Each visible target must use a single combined flush.
    for (const auto &mode : kModes) {
        const auto origin = r.hw.nowUs();
        unsigned n = 0;
        for (auto q : {plain,scaled,compact,small,compressed,half,small,scaled,boot}) {
            const auto due = origin + ++n*1000000ull/mode.hz;
            r.hw.nextFrame = due;
            show(q);
            CHECK(r.hw.nowUs() == due);
        }
    }
    show(half);
    refuse(r,scaled,kSm8750DpuFlipSize,false);
    for (auto [w,h] : {std::pair{1523,2432},{950,1520},{952,1519},{1906,2432},{1524,3042},{1902,3037}})
        refuse(r,frame(large,7680,w,h));
    auto tooLarge = frame(large,7680,1890,3040);
    tooLarge.format = y700frame::kUbwc;
    tooLarge.planes = 1;
    refuse(r,tooLarge);
    for (bool x : {false,true}) {
        bad = frame(large,pitch);
        (x ? bad.width : bad.height) += 2;
        refuse(r,bad);
        (x ? bad.sourceX : bad.sourceY) = 1;
        refuse(r,bad);
        bad = frame(large,7680, x ? 1904 : 1524, x ? 2432 : 3040);
        (x ? bad.sourceWidth : bad.sourceHeight) = 0;
        refuse(r,bad);
    }
    refuse(r,frame(large,6112),kSm8750DpuFlipStride);
    refuse(r,frame(large,6088,1522),kSm8750DpuFlipStride);
    refuse(r,req(&large,7632),kSm8750DpuFlipStride);
    bad = compressed;
    bad.sourceWidth = 1524;
    bad.sourceHeight = 2432;
    refuse(r,bad);
    verify(half);
    show(small);
    r.dpu.regs[pipe(1)+kUbwcError] = 1;
    r.f.watch();
    CHECK(r.f.st.decodeErrors == 1 && r.f.state == State::ready);
    verify(boot);
    refuse(r,small,kSm8750DpuFlipFormat);

    // Drain before replacing with boot, or discover the late latch on the next request.
    for (bool late : {false,true}) {
        r.dpu.latchNever = true;
        CHECK(r.f.request(scaled,true) == kSm8750DpuFlipLatch && !scaled.latched);
        const int pending = r.f.slots.pending;
        CHECK(pending >= 0 && r.f.unlatched && r.dpu.pendingFlush == 3 && r.f.slots.shown < 0);
        for (unsigned i : {0u,1u}) CHECK(r.dpu.act(i,kSrc0Addr) == kSplash && r.dpu.act(i,kSrcSize) == dst);
        r.dpu.latchNever = false;
        if (!late) {
            show(boot);
            CHECK(r.f.st.lateLatches == 1);
            continue;
        }
        r.dpu.frame();
        CHECK(r.f.request(scaled,true) == kSm8750DpuFlipShown && !scaled.latched);
        CHECK(r.f.st.lateLatches == 2 && r.f.slots.shown == pending && r.f.slots.pending < 0);
        verify(scaled);
    }

    // After a failed revert and a power transition the boot address alone is insufficient.
    r.dpu.latchNever = true;
    r.smmu.fault(r.f.current.base,3,2);
    r.f.watch();
    CHECK(r.f.state == State::failed && r.f.unlatched && r.f.current.surface && a.refs);
    r.dpu.latchNever = false;
    r.dpu.frame();
    r.f.invalidateCleanEpochs();
    const auto writes = r.dpu.writes.size();
    for (unsigned i : {0u,1u}) for (auto addr : {kSrcSize,kSrcXy,kOutSize,kOutXy,0xa04u}) {
        if (!r.f.unlatched) break;
        auto &word = r.dpu.regs[pipe(i)+addr];
        word ^= 1;
        r.f.settle();
        if (!r.f.unlatched) std::printf("retired boot with stale VIG%u +%#x\n",i,addr);
        CHECK(r.f.unlatched && r.f.current.surface && r.f.slots.shown >= 0 && a.refs);
        word ^= 1;
    }
    r.f.settle();
    CHECK(!r.f.unlatched && r.dpu.writes.size() == writes);
    verify(boot);
    r.f.revert("scale test cleanup");
    CHECK(!r.f.smmuOn && !r.hw.liveCookies);
    for (const auto *surface : {&a,&b,&packed,&tiles,&linear,&full,&large})
        checkSurfaceReleased(*surface);

    // CTL_FLUSH can clear despite one missing scaler write. Do not
    // acknowledge the bad frame or recycle the displayed surface.
    for (unsigned lane : {0u,1u}) {
        for (auto field : {0xa04u,0xa10u,0xa20u,0xa90u,0x100u}) {
            Rig p;
            CHECK(p.ready());
            p.dpu.dropOnce = pipe(lane)+field;
            CHECK(p.f.request(scaled,true) == kSm8750DpuFlipLatch && !scaled.latched);
            CHECK(!p.dpu.dropOnce && p.f.unlatched && !p.f.programmedValid);
            CHECK(p.f.request(next,true) == kSm8750DpuFlipShown && next.latched);
            CHECK(p.f.current.surface && p.f.programmedValid && !p.f.unlatched);
            p.f.revert("end");
            CHECK(!p.hw.liveCookies);
        }
        for (bool late : {false,true}) for (auto field : {kSrcSize,0xa04u}) {
            Rig p;
            CHECK(p.ready() && p.f.request(scaled,true) == kSm8750DpuFlipShown);
            const auto slot = p.f.slots.shown;
            p.dpu.dropOnce = pipe(lane)+field;
            p.dpu.latchNever = late;
            CHECK(p.f.request(boot) == kSm8750DpuFlipLatch && !boot.latched);
            p.dpu.latchNever = false;
            p.dpu.frame();
            p.f.settle();
            CHECK(p.f.unlatched && p.f.current.surface && p.f.slots.shown == slot && a.refs);
            CHECK(p.f.request(boot) == kSm8750DpuFlipShown && boot.latched);
            CHECK(!p.f.current.surface && p.f.slots.shown < 0 && !p.f.unlatched);
            p.f.revert("end");
            CHECK(!p.hw.liveCookies);
        }
    }

    // Same source size, different decoder state. A geometry-only readback
    // cannot distinguish the two. Both directions must also work late.
    for (unsigned lane : {0u,1u}) for (bool late : {false,true}) for (bool tiled : {false,true}) {
        for (auto reg : {kSrc0Addr,kSrc2Addr,kYStride1,kOpMode,kSrcFormat,kUnpack,kUbwcStatic,
                         kFetchConfig,kCdpCntl,kCreqLut0,kCreqLut1}) {
            Rig p;
            auto from = tiled ? scaled : small, to = tiled ? small : scaled;
            CHECK(p.ready() && p.f.request(from,true) == kSm8750DpuFlipShown);
            const auto shown = p.f.slots.shown;
            p.dpu.dropOnce = pipe(lane)+reg;
            p.dpu.latchNever = late;
            CHECK(p.f.request(to,true) == kSm8750DpuFlipLatch && !to.latched);
            p.dpu.latchNever = false;
            p.dpu.frame();
            p.f.settle();
            CHECK(!p.dpu.dropOnce && p.f.slots.shown == shown && !p.f.st.lateLatches);
            CHECK(p.f.current.flagsStride == (tiled ? 0u : 128u));
            CHECK(p.f.request(to,true) == kSm8750DpuFlipShown && to.latched && !p.f.unlatched);
            CHECK(p.dpu.act(lane,kOpMode) == (scale::kPixelExtension | unsigned(tiled)));
            CHECK(p.dpu.act(lane,kSrc0Addr) == p.f.current.base && p.f.slots.pending < 0);
            p.f.revert("end");
            CHECK(!p.hw.liveCookies);
        }
    }

    // VIG1 reports bad phase after both addresses actually latched. Further
    // timeouts can overwrite pending. Filling the four windows must not
    // translate the still-scanned IOVA to the fifth surface's pages.
    {
        Rig p;
        CHECK(p.ready() && p.f.request(plain,true) == kSm8750DpuFlipShown);
        p.hw.onVsyncIrq = [&] { p.dpu.regs[pipe(1)+0xa10] = 0; return false; };
        CHECK(p.f.request(scaled,true) == kSm8750DpuFlipLatch && !scaled.latched);
        p.hw.onVsyncIrq = {};
        const auto live = p.dpu.act(0,kSrc0Addr);
        CHECK(p.f.slots.pending >= 0 && live == sm::slotIova(unsigned(p.f.slots.pending)));
        p.dpu.latchNever = true;
        for (auto q : {small,compressed,next}) {
            CHECK(p.f.request(q,true) == kSm8750DpuFlipLatch && !q.latched);
            uint64_t actual = 0;
            CHECK(a.refs && p.smmu.translate(live,&actual) && actual == a.pages[0]);
            CHECK(p.dpu.act(1,kSrc0Addr) == live && p.dpu.lastFetch.front() == a.pages[0]);
        }
        p.dpu.latchNever = false;
        CHECK(p.f.request(boot) == kSm8750DpuFlipShown && boot.latched && !p.f.unlatched);
        CHECK(p.f.request(next,true) == kSm8750DpuFlipShown && next.latched);
        p.f.revert("end");
        CHECK(!p.hw.liveCookies);
    }

    // A pending base is not a cursor-only completion. Conversely a base
    // retry with cursor Keep must preserve the last confirmed glyph.
    {
        Rig p;
        FakeSurface glyph(0x940000000ull,64*256), other(0x950000000ull,64*256);
        auto move = boot;
        move.keepBase = 1;
        move.cursor = curReq(&glyph,928,400);
        CHECK(p.ready() && p.f.request(plain,true) == kSm8750DpuFlipShown);
        p.dpu.latchNever = true;
        CHECK(p.f.request(scaled,true) == kSm8750DpuFlipLatch);
        const auto pending = p.f.slots.pending;
        p.dpu.latchNever = false;
        CHECK(p.f.request(move,true) == kSm8750DpuFlipLatch && !move.latched && p.f.unlatched);
        p.dpu.frame();
        CHECK(p.f.request(move,true) == kSm8750DpuFlipShown && move.latched);
        CHECK(p.f.slots.shown == pending && p.f.slots.pending < 0 && p.f.current.base == p.dpu.act(1,kSrc0Addr));
        const auto glyphSlot = p.f.cursorSlots.shown;
        auto combined = small;
        combined.cursor = curReq(&other,948,407);
        p.dpu.dropOnce = pipe(8)+kSrc0Addr;
        CHECK(p.f.request(combined,true) == kSm8750DpuFlipLatch && !combined.latched);
        CHECK(p.f.cursorSlots.shown == glyphSlot && glyph.refs && other.refs);
        CHECK(p.f.request(next,true) == kSm8750DpuFlipShown && next.latched);
        CHECK(p.f.cursorSlots.shown == glyphSlot && p.f.cursorSlots.pending < 0);
        CHECK(p.dpu.act(8,kSrc0Addr) == sm::cursorSlotIova(unsigned(glyphSlot)));
        CHECK(p.dpu.act(8,kOutXy) == (400u<<16 | 928) && p.f.cursorCurrent.visible());
        move.cursor = curReq(nullptr,0,0);
        p.dpu.latchNever = true;
        CHECK(p.f.request(move,true) == kSm8750DpuFlipLatch);
        CHECK(p.f.request(move,true) == kSm8750DpuFlipLatch && !move.latched && p.f.cursorSlots.shown == glyphSlot);
        p.dpu.latchNever = false;
        CHECK(p.f.request(move,true) == kSm8750DpuFlipShown && move.latched && p.f.cursorSlots.shown < 0);
        p.f.revert("end");
        CHECK(!p.hw.liveCookies);
    }

    // A missed CTL write leaves correct shadows and the old active pipes.
    // Exercise a single loss and a persistent failure, then recover.
    {
        struct Measured : HostHw {
            using HostHw::HostHw;
            bool loseFlush = false, edgeOnRestore = false;
            unsigned reads = 0;
            uint32_t rd(uint64_t pa) { ++reads; return HostHw::rd(pa); }
            void wr(uint64_t pa,uint32_t v) {
                if (!(loseFlush && pa == DpuModel::kFlush)) HostHw::wr(pa,v);
                if (edgeOnRestore && pa == kMdp+kPipes[0].base+kSrcSize) {
                    edgeOnRestore = false;
                    CHECK(!dpu.pendingFlush);
                    dpu.frame();
                }
            }
        };
        Rig p;
        Measured hw{p.dpu,p.smmu,p.ram};
        Flipper<Measured> f{hw};
        f.cfg = p.f.cfg;
        f.cfg.level = 4;
        f.pages = p.pageList.data();
        CHECK(f.ladder(p.s,p.m,false) && f.request(plain,true) == kSm8750DpuFlipShown);
        p.dpu.dropOnce = DpuModel::kFlush;
        CHECK(f.request(scaled,true) == kSm8750DpuFlipShown && scaled.latched && scaled.latchUs);
        CHECK(p.dpu.act(0,kSrc0Addr) == f.current.base && p.dpu.act(1,kSrc0Addr) == f.current.base);
        hw.reads = 0;
        CHECK(f.request(next,true) == kSm8750DpuFlipShown && next.latched);
        CHECK(hw.reads < 20); // address flips do not replay a full QSEED comparison
        const auto live = f.current.base;
        hw.loseFlush = true;
        CHECK(f.request(boot) == kSm8750DpuFlipLatch && !boot.latched);
        p.dpu.frame();
        f.settle();
        CHECK(f.unlatched && f.current.base == live && p.dpu.act(1,kSrc0Addr) == live && b.refs);
        hw.loseFlush = false;
        CHECK(f.request(boot) == kSm8750DpuFlipShown && boot.latched && !f.unlatched);
        // A frame start immediately after VIG0's first restore write
        // used to latch 952x3040 on the still-mapped 1524x2432 image.
        for (auto back : {plain,boot}) {
            p.dpu.latchNever = true;
            CHECK(f.request(scaled,true) == kSm8750DpuFlipLatch);
            p.dpu.latchNever = false;
            hw.edgeOnRestore = true;
            CHECK(f.request(back,true) == kSm8750DpuFlipShown && back.latched);
            CHECK(!hw.edgeOnRestore && f.state == State::ready && !f.fsr() && !f.st.underruns);
        }
        f.revert("end");
        CHECK(!hw.liveCookies);
    }

    // A missing source size used to fault against the smaller allocation
    // during the first scan, before normal post-latch checks could run.
    for (unsigned lane : {0u,1u}) {
        Rig p;
        CHECK(p.ready() && p.f.request(plain,true) == kSm8750DpuFlipShown);
        const auto live = p.f.current;
        const auto count = p.dpu.flushWrites;
        p.dpu.dropOnce = pipe(lane)+kSrcSize;
        CHECK(p.f.request(scaled,true) == kSm8750DpuFlipLatch && !scaled.latched);
        CHECK(p.dpu.flushWrites == count && p.f.state == State::ready && !p.f.fsr());
        CHECK(sameTarget(p.f.current,live) && p.dpu.act(lane,kSrc0Addr) == live.base);
        CHECK(p.f.request(scaled,true) == kSm8750DpuFlipShown && scaled.latched);
        p.f.revert("end");
        CHECK(!p.hw.liveCookies);
    }

    // The old compressed frame can report an error while the new
    // submission is waiting for its CTL drain. Never clear it by staging
    // the next compressed surface, even on an identical-size retry.
    for (unsigned lane : {0u,1u}) for (bool same : {false,true}) {
        Rig p;
        CHECK(p.ready() && p.f.request(plain,true) == kSm8750DpuFlipShown);
        p.dpu.latchNever = true;
        CHECK(p.f.request(small,true) == kSm8750DpuFlipLatch);
        p.dpu.latchNever = false;
        bool injected = false;
        p.hw.onVsyncIrq = [&] {
            if (!injected) p.dpu.regs[pipe(lane)+kUbwcError] = 1;
            injected = true;
            return false;
        };
        auto &q = same ? small : compressed;
        const auto count = p.dpu.flushWrites;
        CHECK(p.f.request(q,true) == kSm8750DpuFlipLatch && !q.latched);
        CHECK(injected && p.dpu.flushWrites == count && p.f.st.lateLatches == 1 && p.f.st.decodeErrors == 1);
        p.hw.onVsyncIrq = {};
        CHECK(p.f.request(boot) == kSm8750DpuFlipShown && !p.f.current.surface);
        CHECK(p.f.request(q,true) == kSm8750DpuFlipFormat && !q.latched);
        CHECK(p.f.request(scaled,true) == kSm8750DpuFlipShown && scaled.latched);
        p.f.revert("end");
        CHECK(!p.hw.liveCookies);
    }

    // No prior shown slot on the first timed-out frame. The watch must
    // discover the late latch and keep the mapping on a failed fault revert.
    for (unsigned lane : {0u,1u}) {
        Rig p;
        auto big = frame(large,pitch);
        CHECK(p.ready());
        p.dpu.latchNever = true;
        CHECK(p.f.request(big,true) == kSm8750DpuFlipLatch && p.f.watching());
        p.dpu.latchNever = false;
        p.dpu.frame();
        p.f.watch();
        CHECK(p.f.st.lateLatches == 1 && p.f.current.surface && p.f.slots.shown >= 0);
        p.dpu.dropOnce = pipe(lane)+kSrc0Addr;
        p.smmu.fault(p.f.current.base,3,2);
        p.f.watch();
        p.f.settle();
        CHECK(p.f.state == State::failed && p.f.unlatched && p.f.smmuOn && large.refs);
        CHECK(p.f.slots.shown >= 0 && p.f.current.surface && !p.dpu.dropOnce);
        p.f.revert("end");
        CHECK(!p.hw.liveCookies && !p.f.smmuOn);
    }

    for (bool prior : {false,true}) {
        Rig p;
        CHECK(p.ready() && p.f.request(scaled,true) == kSm8750DpuFlipShown);
        if (prior) p.smmu.fault(p.f.current.base,3,2);
        else p.smmu.faultAfter = 1;
        CHECK(p.f.request(boot) == kSm8750DpuFlipFault && !boot.latched);
        CHECK(p.f.state == State::failed && !p.f.current.surface && !p.f.smmuOn && !p.hw.liveCookies);
    }

    enum Fault { version0, version1, shifted, split, fourPipes, fetch, singleDsi, extraDsi };
    for (auto fault : {version0,version1,shifted,split,fourPipes,fetch,singleDsi,extraDsi}) {
        Rig p(fault == shifted ? 1 : fault == fourPipes ? 3 : 0);
        if (fault <= version1) p.dpu.regs[pipe(fault)+0xa00] = 0;
        if (fault == fetch) p.dpu.regs[kMdp+kCtlBase+kCtlFetchActive] = 1u<<16;
        if (fault == singleDsi || fault == extraDsi)
            p.dpu.regs[kMdp+kCtlBase+kCtlIntfActive] = fault == singleDsi ? 2 : 7;
        survey(p.s,[&](uint64_t pa) { return p.dpu.rd(pa); });
        if (fault == split) {
            // Live geometry changed between survey and setup.
            p.dpu.regs[pipe(1)+kOutXy] = 951;
            p.dpu.latchPipe(1);
        }
        CHECK(p.ready() && !p.f.scaleReady);
        if (fault <= version1) CHECK(p.f.ubwcReady);
        refuse(p,scaled);
        refuse(p,compact);
    }
    if (!failures) puts("PASS TM03 dual VIG QSEED, 165 Hz, tight BGRA, AGX, native, boot, late latch, faults and geometry");
}
#endif
