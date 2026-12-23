// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Host tests only. Wire EDIDs and memory grants here are synthetic.
#pragma once
#include "SplitPlan.h"

static void testSplitPlanY700() {
    namespace sp = y700dp::split;
    // Test the production single-store path separately from the hypothetical
    // two-store XRGB8888 model below. Never grant a second page for a split.
    constexpr erhaidpext::Timing uhd{1001,3840,2160,60,594000000,176,88,296,8,10,72};
    constexpr erhaidpext::Timing high{1002,2560,1440,240,972680000,48,32,80,3,5,42,1};
    constexpr erhaidpext::Timing qhd{1003,2560,1440,144,580080000,48,32,80,3,5,33,1};
    constexpr uint32_t a=erhaidpext::kFramebufferPhys, b=erhaidpext::kFramebufferBPhys;
    sp::Scanout out{};
    for (auto mode : {uhd,high,qhd,erhaidpext::kTimings[0]}) {
        CHECK(out.configure(mode) && out.validFrame(a) && !out.validFrame(a+4));
        const bool two=(mode.id==uhd.id || mode.id==high.id);
        const uint64_t ht=mode.width+mode.hfp+mode.hsync+mode.hbp;
        const uint64_t vt=mode.height+mode.vfp+mode.vsync+mode.vbp;
        CHECK(out.dual==two && out.packed()==(mode.id==uhd.id));
        CHECK(out.hTotal*out.vTotal*uint64_t(mode.pixelHz)==ht*vt*out.pixelHz);
        CHECK(out.polarity==(mode.polarity^3u) && out.wireHz==mode.pixelHz);
        CHECK(out.size()==((mode.height<<16)|(mode.width>>(two?1:0))));
        CHECK(out.validFrame(b)==(mode.id==1000));
        CHECK(out.stride()==mode.width*(out.packed()?2:4));
        if (!two) {
            CHECK(out.hfp==mode.hfp && out.hbp==mode.hbp && out.laneWidth()==mode.width);
            continue;
        }
        CHECK(!out.hfp && !out.vfp && out.hbp*2==mode.hfp+mode.hbp && out.vbp==mode.vfp+mode.vbp);
        const uint64_t half=out.laneWidth()*(out.packed()?2:4);
        const uint64_t lastLine=uint64_t(a)+uint64_t(out.stride())*(mode.height-1);
        CHECK(half*2==out.stride() && !(half%64));
        CHECK(lastLine+half*2+16384<=erhaidpext::kEnd);
    }
    auto edge=uhd;
    edge.hfp++; edge.hbp--; // fold before halving, no lost tick
    CHECK(out.configure(edge) && out.hbp==236 && out.hTotal==2200);
    edge.hbp++;
    CHECK(!out.configure(edge));
    edge=uhd; edge.hsync++; edge.hbp--;
    CHECK(!out.configure(edge));
    edge=uhd; edge.pixelHz=594001000;
    CHECK(!out.configure(edge));
    edge=uhd; edge.hbp=65536;
    CHECK(!out.configure(edge));
    edge=uhd; edge.vbp=UINT32_MAX;
    CHECK(!out.configure(edge));
    edge=high; edge.pixelHz=0;
    CHECK(!out.configure(edge));
    edge=high; edge.width=2561;
    CHECK(!out.configure(edge));
    edge=uhd; edge.hfp=1276; edge.pixelHz=297000000; edge.refreshHz=24;
    CHECK(out.configure(edge) && out.waitLimitUs()==46667);
    puts("Y700 split scanout: two pixels/clock, full pitch, both halves and 16 KiB headroom");

    using R = sp::Result;
    static_assert(!sp::mixers(0) && sp::mixers(2560) == 1 && sp::mixers(2561) == 2);
    static_assert(sp::mixers(4096) == 2 && !sp::mixers(4097));
    const auto sink = multiBlockEdid(); // CTA VICs 97 and 95, plus a reduced-blanking DTD
    constexpr DpLink hbr2{kDpHbr2Khz, 4}, hbr3{kDpHbr3Khz, 4}, mixed{kDpHbr3Khz, 2};
    constexpr uint64_t start = (sp::identityStart + sp::identityEnd) / 2;
    constexpr uint64_t frame = 3840ull * 2160 * 4, length = frame + sp::guard;
    auto grant = [](uint64_t pa, uint64_t n) {
        return sp::Store{{pa, n}, n, true, true, true};
    };
    sp::Range busy[]{{start - sp::page, sp::page}, {start + 2 * length, sp::page}};
    const sp::Snapshot good{3, 3, true, true, true, true, true, sp::required, 0,
                            594000, 2376000000ull,
                            {grant(start, length), grant(start + length, length)}, busy, 2};
    sp::Plan plan{};
    auto run = [&](const sp::Snapshot &s, const auto &bytes, const DpTiming &mode, DpLink link) {
        const auto result = sp::preflight(bytes.data(), bytes.size(), mode, link, s, plan);
        if (result != R::Candidate)
            CHECK(!plan.resources && !plan.pitch && !plan.half[0].first[0] && !plan.half[1].last[1]);
        return result;
    };
    auto test = [&](const sp::Snapshot &s){ return run(s, sink, k4k60Cta, hbr2); };
    CHECK(test(good) == R::Candidate);
    CHECK(plan.resources == sp::required && plan.pitch == 15360 && plan.frameBytes == 33177600);
    CHECK(plan.storeBytes == 33193984 && plan.rgbKbps == 14256000 && plan.stream.validSymbols == 53);
    CHECK(plan.activeReadBytesPerSec == 1990656000 && plan.peakReadBytesPerSec == 2376000000ull);
    for (unsigned i = 0; i < 2; ++i) {
        const auto &left = plan.half[0], &right = plan.half[1];
        const auto base = good.stores[i].allocation.base;
        CHECK(left.dma == 0 && left.lm == 4 && left.pp == 4 && !left.x && left.width == 1920);
        CHECK(right.dma == 1 && right.lm == 5 && right.pp == 5 && right.x == 1920 && right.width == 1920);
        CHECK(left.first[i] == base && right.first[i] == base + 7680);
        CHECK(left.last[i] == base + frame - 7681 && right.last[i] == base + frame - 1);
        CHECK(right.last[i] + 1 + sp::guard == base + length);
    }
    CHECK(run(good, sink, k4k60Cta, hbr3) == R::Candidate && plan.stream.validSymbols == 36);
    CHECK(run(good, sink, k4k60Cta, mixed) == R::Link);
    CHECK(run(good, sink, k4k60Cta, {kDpHbr3Khz, 3}) == R::Link);
    CHECK(run(good, sink, k4k30, mixed) == R::Candidate && plan.stream.validSymbols == 36);
    CHECK(plan.activeReadBytesPerSec == 995328000 && plan.rgbKbps == 7128000);
    CHECK(run(good, sink, k4k60Rb, hbr2) == R::Candidate);
    CHECK(run(good, sink, k1440p60, hbr3) == R::SingleMixer);
    CHECK(run(good, wireEdid({baseBlock(k1440p60)}), k4k60Cta, hbr3) == R::NotAdvertised);
    auto bad = sink;
    bad.back() ^= 1;
    CHECK(run(good, bad, k4k60Cta, hbr3) == R::BadEdid);
    CHECK(sp::preflight(nullptr, 0, k4k60Cta, hbr3, good, plan) == R::BadEdid);
    auto changed = k4k60Cta;
    changed.vSyncPositive = false;
    CHECK(run(good, sink, changed, hbr3) == R::NotAdvertised);
    // 4096 cannot fit an EDID base DTD's 12-bit width. Use CTA VIC 98.
    Block cta{2, 3, 6, 0, 0x41, 98};
    seal(cta.data());
    const auto cinema = wireEdid({baseBlock(k1080p60, 1), cta});
    constexpr DpTiming dci{297000,4096,1404,1020,88,2160,90,8,10,true,true};
    CHECK(run(good, cinema, dci, hbr2) == R::UnprovenMemory);
    auto wider = good;
    constexpr uint64_t dciBytes = 4096ull * 2160 * 4;
    for (unsigned i = 0; i < 2; ++i)
        wider.stores[i] = grant(start - (2 - i) * (dciBytes + sp::guard) - sp::page,
                                dciBytes + sp::guard);
    CHECK(run(wider, cinema, dci, hbr2) == R::Candidate);
    CHECK(plan.pitch == 16384 && plan.frameBytes == 35389440 && plan.activeReadBytesPerSec == 849346560);
    CHECK(plan.half[0].width == 2048 && plan.half[1].x == 2048);
    CHECK(plan.half[1].last[1] == start - sp::page - sp::guard - 1);
    // DisplayID Type VII can express the over-width boundary and 4:2:0-only modes.
    auto encoded = [](const DpTiming &t, bool y420 = false) {
        auto display = displayIdTimingBlock(true);
        auto pair = [&](unsigned index, unsigned value) {
            display[index] = uint8_t(value);
            display[index + 1] = uint8_t(value >> 8);
        };
        pair(8, t.pixelKhz - 1);
        display[10] = uint8_t((t.pixelKhz - 1) >> 16);
        display[11] = y420 ? 0x80 : 0;
        pair(12, t.hActive - 1);
        pair(14, t.hBlank - 1);
        pair(16, (t.hSyncOffset - 1) | (t.hSyncPositive ? 0x8000 : 0));
        pair(18, t.hSyncWidth - 1);
        pair(20, t.vActive - 1);
        pair(22, t.vBlank - 1);
        pair(24, (t.vSyncOffset - 1) | (t.vSyncPositive ? 0x8000 : 0));
        pair(26, t.vSyncWidth - 1);
        sealDisplayId(display);
        return wireEdid({baseBlock(k1080p60, 1), display});
    };
    constexpr DpTiming wide60{594000,4096,304,88,88,2160,90,8,10,true,true};
    CHECK(run(wider, encoded(wide60), wide60, hbr2) == R::Candidate);
    CHECK(plan.activeReadBytesPerSec == 2123366400 && plan.stream.validSymbols == 53);
    CHECK(run(wider, encoded(wide60, true), wide60, hbr3) == R::NotAdvertised);
    for (unsigned width : {4097,4095,4080}) {
        auto mode = wide60;
        mode.hActive = width;
        mode.hBlank = 4400 - width;
        CHECK(run(wider, encoded(mode), mode, hbr3) == R::Geometry);
    }
    auto tooTall = wide60;
    ++tooTall.vActive;
    CHECK(run(wider, encoded(tooTall), tooTall, hbr3) == R::Geometry);
    auto tooFast = wide60;
    --tooFast.vBlank;
    CHECK(run(wider, encoded(tooFast), tooFast, hbr3) == R::Geometry);
    for (unsigned i = 1; i <= sp::Merge45; i <<= 1) {
        auto s = good;
        s.occupied = i;
        CHECK(test(s) == R::ResourceBusy);
        s.occupied = 0;
        s.verified &= ~i;
        CHECK(test(s) == R::ResourceBusy);
    }
    auto s = good;
    --s.edidGeneration; CHECK(test(s) == R::Stale);
    s = good; s.trainedSst = false; CHECK(test(s) == R::Link);
    s = good; s.identityLive = false; CHECK(test(s) == R::State);
    s = good; s.faultFree = false; CHECK(test(s) == R::State);
    s = good; s.poweredAndIdle = false; CHECK(test(s) == R::State);
    s = good; --s.pixelLimitKhz; CHECK(test(s) == R::Budget);
    s = good; --s.spareReadBytesPerSec; CHECK(test(s) == R::Budget);
    s = good; s.exclusionsComplete = false; CHECK(test(s) == R::UnprovenMemory);
    s = good; s.excluded = nullptr; CHECK(test(s) == R::UnprovenMemory);
    s = good; s.stores[0].exclusivePinned = false; CHECK(test(s) == R::UnprovenMemory);
    s = good; s.stores[0].coherent = false; CHECK(test(s) == R::UnprovenMemory);
    s = good; s.stores[1].guardZeroed = false; CHECK(test(s) == R::UnprovenMemory);
    s = good; --s.stores[1].contiguousBytes; CHECK(test(s) == R::UnprovenMemory);
    s = good; s.stores[1] = grant(start + length, frame); CHECK(test(s) == R::UnprovenMemory);
    s = good; s.stores[1] = grant(start + frame, length); CHECK(test(s) == R::Overlap);
    s = good; s.stores[1] = grant(erhaidpext::kBase, length); CHECK(test(s) == R::Overlap);
    s = good; s.stores[1] = grant(sp::identityEnd - frame, length); CHECK(test(s) == R::InvalidRange);
    s = good; s.stores[1] = grant(sp::identityStart - sp::page, length); CHECK(test(s) == R::InvalidRange);
    s = good; s.stores[1] = grant(UINT64_MAX - sp::page + 1, length); CHECK(test(s) == R::InvalidRange);
    s = good; ++s.stores[0].allocation.base; CHECK(test(s) == R::InvalidRange);
    s = good; s.stores[0].allocation.bytes = UINT64_MAX; CHECK(test(s) == R::InvalidRange);
    s = good; --s.stores[0].allocation.bytes; CHECK(test(s) == R::UnprovenMemory);
    busy[1] = {start + 2 * length - 1, 1}; CHECK(test(good) == R::Overlap);
    busy[1] = {UINT64_MAX, 2}; CHECK(test(good) == R::InvalidRange);
    printf("Y700 offline split checks: CTA 97/95/98, RGB8, two mixers, guards and conflicts\n");
}
