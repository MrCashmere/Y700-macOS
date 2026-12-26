// SPDX-License-Identifier: BSD-2-Clause-Patent
// Inserted into the staged Display I3 switcher, under the flip transaction lock.
// DpuHw.h and DpuSlices.h enable both frame and line counting on INTF1/2.
constexpr uint32_t kIntfCountEn = 0x0a8u, kIntfStatus = 0x26cu;

// INTF_CONFIG has reserved bits. A failed read sets the fetch bit too.
bool readConfig(uintptr_t intf, uint32_t &value) {
    value = rd32(intf+kIntfConfig);
    return value != ~0u;
}

bool refreshActive(uint32_t (&config)[2]) {
    auto enabled = [](uint32_t word, uint32_t mask) {
        return word != ~0u && (word & mask) == mask;
    };
    if (!enabled(rd32(gRegs.gdsc), 1u<<31)) return false;
    for (unsigned i=0; i<2; ++i) {
        const uintptr_t intf = gRegs.intf[i];
        if (!enabled(rd32(intf+kIntfEn),1) || !enabled(rd32(intf+kIntfStatus),1) ||
            !enabled(rd32(intf+kIntfCountEn),3) || !enabled(rd32(gRegs.dsi[i]+kDsiCtrl),1) ||
            !readConfig(intf,config[i])) return false;
    }
    return true;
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
