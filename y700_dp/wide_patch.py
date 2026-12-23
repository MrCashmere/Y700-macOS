# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Drive DP P0 in lockstep with INTF0 without changing wire timing."""
# See Linux drivers/gpu/drm/msm/dp/{dp_ctrl,dp_panel}.c for the
# pixel-clock / 2, original MSA and DP_INTF_CONFIG_DATABUS_WIDEN pairing.


def apply(s):
    def once(old, new):
        nonlocal s
        if s.count(old) != 1:
            raise ValueError(old)
        s = s.replace(old, new)

    # Use the actual integer TU chosen by the bridge. The generic model
    # budgets a fixed TU of 64, but the hardware is programmed for 32..64.
    begin = s.index('    uint32_t tuReg = 0, validBoundary = 0;',
                    s.index('bool DpBridge::startTpgStream('))
    end = s.index('    const uint32_t htot = msa.hTotal', begin)
    tu = s[begin:end]
    s = s[:begin] + s[end:]
    once('''    if (!fQmpVcoDivKhz || timed.pixelKhz >= fQmpVcoDivKhz) return false;
    const Mnd mnd = solvePixelMnd(timed.pixelKhz, fQmpVcoDivKhz);''', tu + '''    const auto wire = y700dp::entry(timing, erhaidpext::kDefaultTimingId);
    const bool wide = erhaidpext::wideBus(wire);
    const uint32_t busKhz = erhaidpext::busTiming(wire).pixelHz / 1000u;
    if (!busKhz || busKhz >= fQmpVcoDivKhz) return false;
    const Mnd mnd = solvePixelMnd(busKhz, fQmpVcoDivKhz);
    if (wide) {
        // The MSA, link utilization, and TU delay all use RGB888 wire
        // pixels. Leave at least FS/FE in each TU and four blank pixels.
        const uint32_t valid = validBoundary & 0xffffu;
        const uint32_t delay = validBoundary >> 16;
        if (!dpuOut || link.rateKhz != fQmpRateKhz ||
            !valid || valid + 2u > tuReg + 1u || timed.hBlank <= 4u ||
            uint64_t(delay) * timed.pixelKhz >= uint64_t(timed.hBlank - 4u) * link.rateKhz) {
            strlcpy(fLastError, "wide-tu-budget", sizeof fLastError);
            return false;
        }
        // The pixel RCG uses the QMP VCO divider clock with no additional
        // HID division. Refuse a stale divider or >10 ppm M/N error.
        const uint64_t want = uint64_t(busKhz) * mnd.n;
        const uint64_t got = uint64_t(fQmpVcoDivKhz) * mnd.m;
        const uint64_t error = want > got ? want - got : got - want;
        if (!mnd.useMnd || !mnd.m || mnd.m >= mnd.n || mnd.n > 0xffffu ||
            error * 100000u > want || (rd(fDispCc, kCcDpPixel0Rcg + kRcgCfg) & 0x1eu)) {
            strlcpy(fLastError, "wide-rcg-divider", sizeof fLastError);
            return false;
        }
        note("DP 2ppc pixel0=%u parent=%u m=%u n=%u tu=%u/%u delay=%u",
             busKhz, fQmpVcoDivKhz, mnd.m, mnd.n, valid, tuReg + 1u, delay);
    }''')
    once('    fPixelClockOn = true;', '''    fPixelClockOn = true;
    if (wide && ((rd(fDispCc, kCcDpPixel0Rcg + kRcgCfg) & 0x371eu) != 0x2200u ||
                 (rd(fDispCc, kCcDpPixel0Rcg + kRcgM) & 0xffffu) != mnd.mReg ||
                 (rd(fDispCc, kCcDpPixel0Rcg + kRcgN) & 0xffffu) != mnd.nReg ||
                 (rd(fDispCc, kCcDpPixel0Rcg + kRcgD) & 0xffffu) != mnd.dReg)) {
        strlcpy(fLastError, "wide-rcg-readback", sizeof fLastError);
        return false;
    }''')
    # P0 access is safe only after the pixel clock has settled. Explicitly
    # clear the bit on a later single-pixel stream, including recovery.
    once('    wr(fDp, kHwDpP0 + kP0IntfConfig, rd(fDp, kHwDpP0 + kP0IntfConfig) & ~0x10u);',
         '''    const uint32_t busBit = wide ? 0x10u : 0u;
    wr(fDp, kHwDpP0 + kP0IntfConfig, (rd(fDp, kHwDpP0 + kP0IntfConfig) & ~0x10u) | busBit);
    if ((rd(fDp, kHwDpP0 + kP0IntfConfig) & 0x10u) != busBit) {
        strlcpy(fLastError, "p0-bus-readback", sizeof fLastError);
        return false;
    }''')
    return s
