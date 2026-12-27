// SPDX-License-Identifier: BSD-2-Clause-Patent
// Inserted into the staged Display I3 switcher, under the flip transaction lock.
// The two COUNT_EN readbacks must agree throughout one transaction.
constexpr uint32_t kIntfCountEn = 0x0a8u, kIntfStatus = 0x26cu;

// INTF_CONFIG has reserved bits. A failed read sets the fetch bit too.
bool readConfig(uintptr_t intf, uint32_t &value) {
    value = rd32(intf+kIntfConfig);
    return value != ~0u;
}

bool refreshActive(uint32_t (&config)[2], uint32_t &countMode) {
    auto enabled = [](uint32_t word, uint32_t mask) {
        return word != ~0u && (word & mask) == mask;
    };
    if (!enabled(rd32(gRegs.gdsc), 1u<<31)) return false;
    for (unsigned i=0; i<2; ++i) {
        const uintptr_t intf = gRegs.intf[i];
        if (!enabled(rd32(intf+kIntfEn),1) || !enabled(rd32(intf+kIntfStatus),1) ||
            !enabled(rd32(gRegs.dsi[i]+kDsiCtrl),1) ||
            !readConfig(intf,config[i])) return false;
        const auto count = rd32(intf+kIntfCountEn);
        if (count && !enabled(count,3)) return false;
        if (countMode == ~0u) countMode = count;
        if (count != countMode) return false;
    }
    return true;
}

// TB322FC can report 0/0 with both counters running. Use the live test
// from DpuSlices.h (readLink/initCounters), without writing COUNT_EN.
// Only the entry gate may sleep. Never wait between the post-vote scan
// window and the first shadow write, or reuse evidence from another call.
bool liveCounters(uint32_t (&config)[2], uint32_t &countMode) {
    if (countMode) return true;
    uint32_t first[2], line[2], lines = 0, clocks = 0;
    bool moved[2] = {};
    for (unsigned i=0; i<2; ++i) {
        const auto base = gRegs.intf[i];
        const auto h = rd32(base+kIntfHsyncCtl), period = rd32(base+kIntfVsyncPeriod);
        const auto width = h >> 16;
        if (h == ~0u || period == ~0u || !width || !period || period % width) return false;
        const auto height = period/width;
        if (i && (height != lines || width != clocks)) return false;
        clocks = width;
        lines = height;
        line[i] = rd32(base+kIntfLineCount);
        if (line[i] > lines) return false;
    }
    for (unsigned i=0; i<2; ++i) first[i] = rd32(gRegs.intf[i]+kIntfFrameCount);
    const auto start = nowUs();
    for (unsigned ms=0; ms<50 && nowUs()-start<50000; ++ms) {
        IOSleep(1);
        if (!refreshActive(config,countMode)) return false;
        const uint32_t a = rd32(gRegs.intf[0]+kIntfFrameCount)-first[0];
        const uint32_t b = rd32(gRegs.intf[1]+kIntfFrameCount)-first[1];
        if (a >= 0x80000000u || b >= 0x80000000u) return false;
        for (unsigned i=0; i<2; ++i) {
            const auto current = rd32(gRegs.intf[i]+kIntfLineCount);
            if (current > lines) return false;
            moved[i] |= current != line[i];
        }
        if (moved[0] && moved[1] && a>=2 && b>=2 && a<=b+1 && b<=a+1) {
            IOLog("Y700RefreshDPU: zero COUNT_EN, live frames %u/%u and both lines moving\n", a,b);
            return true;
        }
    }
    return false;
}

bool activeWindow(uint32_t &left) {
    left = rd32(gRegs.intf[0]+kIntfLineCount);
    const uint32_t right = rd32(gRegs.intf[1]+kIntfLineCount);
    if (left<120 || left>2500 || right<120 || right>2500) return false;
    // A flip can release CTL0 right at the frame edge. At 60/120 Hz
    // line 120 is still in the back porch. Once past the longest porch
    // we can also repair an uncertain or mismatched source timing.
    constexpr auto lastStart = [] {
        uint32_t line = 0;
        for (const auto &mode : y700refresh::kModes)
            if (mode.vbp > line) line = mode.vbp;
        return y700refresh::kLinkVsync + line;
    }();
    if (left > lastStart && right > lastStart) return true;
    // Keep the earlier window for the short-porch modes only when both
    // live interfaces and their DSI hosts agree with the published rate.
    if (timingUnconfirmed) return false;
    const auto *src = y700refresh::findByHz(__atomic_load_n(&gRegs.currentHz, __ATOMIC_ACQUIRE));
    if (!src || left <= y700refresh::kLinkVsync + src->vbp ||
                right <= y700refresh::kLinkVsync + src->vbp) return false;
    for (unsigned i=0; i<2; ++i)
        if (rd32(gRegs.intf[i]+kIntfHsyncCtl) != src->intfHsyncCtl() ||
            rd32(gRegs.intf[i]+kIntfDispVStart) != src->intfDispVStart() ||
            rd32(gRegs.dsi[i]+kDsiActiveV) != src->dsiActiveV()) return false;
    return true;
}

enum class TimingCheck { matched, different, unreadable };

TimingCheck checkTiming(const y700refresh::HardwareMode &m) {
    uint32_t config[2];
    for (unsigned i=0; i<2; ++i)
        if (!readConfig(gRegs.intf[i],config[i])) return TimingCheck::unreadable;
    for (unsigned i=0; i<2; ++i) {
        const uintptr_t intf = gRegs.intf[i], dsi = gRegs.dsi[i];
        if (rd32(intf+kIntfVsyncPeriod) != m.intfVsyncPeriod() ||
            rd32(intf+kIntfHsyncCtl) != m.intfHsyncCtl() ||
            rd32(intf+kIntfVsyncWidth) != m.intfVsyncWidth() ||
            rd32(intf+kIntfDispVStart) != m.intfDispVStart() ||
            rd32(intf+kIntfDispVEnd) != m.intfDispVEnd() ||
            rd32(intf+kIntfProgFetch) != m.intfProgFetch() ||
            !(config[i] & (1u<<31)) ||
            rd32(dsi+kDsiTotal) != m.dsiTotal() ||
            rd32(dsi+kDsiActiveV) != m.dsiActiveV() ||
            rd32(dsi+kDsiActiveH) != y700refresh::kDsiActiveH ||
            rd32(dsi+kDsiActiveHsync) != y700refresh::kDsiActiveHsync ||
            rd32(dsi+kDsiVsyncHpos) != y700refresh::kDsiVsyncHpos ||
            rd32(dsi+kDsiVsyncVpos) != y700refresh::kDsiVsyncVpos ||
            rd32(dsi+kDsiTimingDbMode) != 0) return TimingCheck::different;
    }
    return TimingCheck::matched;
}

// A shared 20 ms limit covers the slower link at 60 Hz. Unsigned
// distance accepts a natural rollover, but not a counter reset.
bool waitForBothFrames(uint32_t left, uint32_t right, uint32_t &after) {
    for (unsigned i=0; i<=80; ++i) {
        after = rd32(gRegs.intf[0]+kIntfFrameCount);
        const uint32_t dl = after-left, dr = rd32(gRegs.intf[1]+kIntfFrameCount)-right;
        if (dl >= 0x80000000u || dr >= 0x80000000u) return false;
        if (dl && dr) return true;
        if (i!=80) IODelay(250);
    }
    return false;
}
