# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Adapt the Y700 scanout path after prepare.out applies its ownership checks."""


def dynamic_output(s):
    def once(old, new):
        nonlocal s
        if s.count(old) != 1:
            raise ValueError(f"unexpected DP output source near {old!r}")
        s = s.replace(old, new)

    def span(start, end, new=""):
        i = s.index(start)
        once(s[i:s.index(end, i + len(start))], new)

    span('constexpr uint32_t kFbStride', 'constexpr uint32_t kFbAddr32')
    once('struct IntfTiming {', '''struct IntfTiming {
    uint32_t width, height;
    uint32_t stride() const { return width * 4u; }
    uint32_t size() const { return (height << 16) | width; }
    bool doubleFrame() const { return erhaidpext::doubleBuffered(width, height); }
    bool validFrame(uint32_t addr) const {
        if (!erhaidpext::fits(width, height)) return false;
        const uint64_t end = uint64_t(addr) + uint64_t(stride()) * height;
        if (addr == kFbAddr32)
            return end <= (doubleFrame() ? erhaidpext::kFramebufferBPhys : erhaidpext::kEnd);
        return doubleFrame() && addr == erhaidpext::kFramebufferBPhys && end <= erhaidpext::kEnd;
    }
    // Include one complete frame even for 23.976 Hz and a small scheduling margin.
    uint32_t waitLimitUs() const {
        const uint64_t frameUs = (uint64_t(hTotal) * vTotal * 1000000ull + pixelHz - 1u) / pixelHz;
        return frameUs < 20000u ? 25000u : uint32_t(frameUs + 5000u);
    }
''')
    span('    if (h.active != kActiveW', '    if (uint32_t(h.total)', '''    out.width = h.active;
    out.height = v.active;
    if (!out.validFrame(kFbAddr32) || !timing.pixelHz || timing.pixelHz > 600000000u ||
        timing.pixelHz % 1000u || !h.total || !v.total || !h.frontPorch || !v.frontPorch ||
        !h.syncWidth || !v.syncWidth || h.syncWidth > 0x7fffu || v.syncWidth > 0x7fffu)
        return false;
''')
    once('return out.hTotal && out.vTotal && out.refreshHz;',
         '''return out.refreshHz >= erhaidpext::kMinRefreshHz && out.refreshHz <= erhaidpext::kMaxRefreshHz;''')
    once('return a.hTotal == b.hTotal', '''return a.width == b.width && a.height == b.height && a.pixelHz == b.pixelHz &&
           a.hTotal == b.hTotal''')
    for fn in ('programDma0', 'programLm4'):
        once(f'void {fn}()', f'void {fn}(const IntfTiming &t)')
        once(f'    {fn}();', f'    {fn}(t);')
    for old, new, count in [('kSize', 't.size()', 4), ('kFbStride', 't.stride()', 2),
                            ('kActiveW', 't.width', 4), ('kActiveH', 't.height', 4)]:
        if s.count(old) != count:
            raise ValueError(f"unexpected DP output geometry references to {old}")
        s = s.replace(old, new)

    # Keep the previous address and ownership on disable timeout. A later stop
    # can retry, but a stale resetFront or flip cannot authorize reuse of B.
    once('void disarmLocked()\n{', '''bool disarmLocked()
{
    gStarted = false;''')
    once('    mmioWr(kCtl1 + kCtlIntfActive, 0);', '''    if ((st & 1u) || (mmioRd(kIntf0 + kIntfEn) & 1u)) {
        note("INTF0 disable timed out (status=0x%08x); keeping previous layout", st);
        return false;
    }
    mmioWr(kCtl1 + kCtlIntfActive, 0);''')
    span('    if (st & 1u) note(', '    // Refuse a CTL1/INTF0', '''    gTouched = false;
    gTiming = {};
    gFrontPhys = kFbAddr32;
    return true;
}

bool runningLocked()
{
    if (!gStarted || !gTouched || !gMdp || !gTiming.validFrame(gFrontPhys) || !y700_dp_current())
        return false;
    const uint32_t status = mmioRd(kIntf0 + kIntfStatus);
    return status != 0xffffffffu && (status & 1u) && (mmioRd(kIntf0 + kIntfEn) & 1u);
}

bool startLocked(const IntfTiming &t)
{
    if (!y700_dp_current() || !ensureMappedLocked()) return false;
    if (gTouched) {
        if (sameTiming(gTiming, t) && runningLocked()) return true;
        if (!disarmLocked()) return false;
    }
    if (gFrontPhys != kFbAddr32 || !t.validFrame(gFrontPhys)) return false;

''')
    # A counter reset on enable can look like a frame advance. Require a
    # new sample after CTL latched, and reject an inaccessible register bank.
    once('    const uint32_t frames0 = mmioRd(kIntf0 + kIntfFrameCount);\n', '')
    once('    bool running = false;', '''    const uint32_t frames0 = mmioRd(kIntf0 + kIntfFrameCount);
    bool running = false;''')
    once('i < 1000; ++i) {             // up to 100 ms for engine', 'flushed && i < 1000; ++i) {  // up to 100 ms for engine')
    once('if ((status & 1u) && frames1 != frames0)', '''if (status != 0xffffffffu && (status & 1u) && frames1 != 0xffffffffu && frames1 != frames0)''')
    once('if (!flushed || !running) {', '''if (!flushed || !running || !(mmioRd(kIntf0 + kIntfEn) & 1u) || !y700_dp_current()) {''')
    once('''        disarmLocked();
        gTouched = false;
        gStarted = false;
        return false;''', '''        disarmLocked();
        return false;''')
    span('    IntfTiming t;\n    if (!makeTiming', '    if (!gLock) {')
    once('    const bool ok = startLocked(t);', '''    IntfTiming t{};
    const bool ok = makeTiming(timing, t) && startLocked(t);''')
    span('        note("stopping external pipeline', '// fix6 double buffer:', '''        disarmLocked();
    }
    IOLockUnlock(gLock);
}

void resetFront()
{
    if (!gLock) return;
    IOLockLock(gLock);
    if (!gTouched && !gStarted) gFrontPhys = kFbAddr32;
    IOLockUnlock(gLock);
}

bool active()
{
    if (!gLock) return false;
    IOLockLock(gLock);
    // A failed disable must block retiming even if the lease was revoked.
    const bool on = gTouched;
    IOLockUnlock(gLock);
    return on;
}

''')
    span('    if (gStarted && gMdp && gTouched && erhaidpext::frame', '        __asm__ volatile("dsb sy"', '''    if (runningLocked() && gTiming.doubleFrame() && gTiming.validFrame(fbPhys) &&
        !(mmioRd(kCtl1 + kCtlFlush) & kDma0FlushBit)) {
''')
    span('        for (unsigned i = 0; i < 1250;', '        uint64_t ns = 0;', '''        const uint64_t limitNs = uint64_t(gTiming.waitLimitUs()) * 1000u;
        for (unsigned i = 0; i < 2500; ++i) {
            if ((mmioRd(kCtl1 + kCtlFlush) & kDma0FlushBit) == 0u) {
                gFrontPhys = fbPhys;
                ok = runningLocked();
                break;
            }
            uint64_t elapsed = 0;
            absolutetime_to_nanoseconds(mach_absolute_time() - t0, &elapsed);
            if (elapsed >= limitNs) break;
            if (elapsed + 2000000ull < limitNs) IOSleep(1);
            else IODelay(20);
        }
''')
    span('        if (ok) gFrontPhys = fbPhys;', '                      fbPhys, us,', '''        if (!ok) note("flipTo 0x%08x: latch unconfirmed in %u us (flush=0x%08x, intf0 status=0x%x)",
''')
    span('    if (gStarted && gMdp && gTouched && (mmioRd', '        uint64_t ns = 0;', '''    if (leadUs && runningLocked() && !gTiming.doubleFrame()) {
        if (leadUs > 2000u) leadUs = 2000u;
        const uint64_t leadNs = uint64_t(leadUs) * 1000u;
        const uint64_t limitNs = uint64_t(gTiming.waitLimitUs()) * 1000u;
        const uint64_t t0 = mach_absolute_time();
        for (unsigned i = 0; i < 2500; ++i) {
            uint64_t elapsed = 0;
            absolutetime_to_nanoseconds(mach_absolute_time() - t0, &elapsed);
            if (elapsed >= limitNs) break;
            const uint32_t line = mmioRd(kIntf0 + kIntfLineCount) & 0xffffu;
            if (line >= gTiming.vTotal) break;
            const uint64_t pixels = uint64_t(gTiming.vTotal - line) * gTiming.hTotal;
            const uint64_t remainNs = pixels * 1000000000ull / gTiming.pixelHz;
            if (remainNs <= leadNs) {
                ok = runningLocked();
                break;
            }
            if (remainNs > leadNs + 2000000ull && elapsed + 2000000ull < limitNs) IOSleep(1);
            else IODelay(20);
        }
''')
    once('(gMdp && gStarted) ? mmioRd', 'runningLocked() ? mmioRd')
    return s
