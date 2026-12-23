// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host verification of Y700 Gen 4 (TB322FU) 60 / 90 / 120 / 165 Hz DFPS timing table
// and IOAVVideoTimingData encoding.
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include "refresh_table.h"

static uint32_t rd32(const uint8_t *p, unsigned off) {
    return uint32_t(p[off]) | (uint32_t(p[off + 1]) << 8) |
           (uint32_t(p[off + 2]) << 16) | (uint32_t(p[off + 3]) << 24);
}

int main() {
    using namespace y700refresh;

    // Live measured INTF pixel clock on TB322FU from y700_display/dpu2_boot.txt: 172,814 kHz.
    constexpr double kIntfPclkHz = 172814000.0;

    // Verify 120 Hz matches live dpu2_boot.txt register-for-register.
    const HardwareMode *m120 = findByHz(120);
    assert(m120 && m120->timingId == 1000 && m120->score == 1000);
    assert(m120->dsiActiveV() == 0x0d2e014eu);
    assert(m120->dsiTotal() == 0x0d4701a7u);
    assert(m120->intfHsyncCtl() == 0x01a80010u);
    assert(m120->intfVsyncPeriod() == 0x0015ff40u);
    assert(m120->intfVsyncWidth() == 0x000006a0u);
    assert(m120->intfDispVStart() == 0x00022930u);
    assert(m120->intfDispVEnd() == 0x0015d42fu);
    assert(m120->intfProgFetch() == 0x0015fd99u);

    // Verify all 4 modes: exact refresh frequency within 0.2%, valid PROG_FETCH inside VFP,
    // unique timing IDs, and valid non-overflowing IOAV timing descriptors.
    const uint32_t expectedHz[4] = {120, 60, 90, 165};
    for (unsigned i = 0; i < kModeCount; ++i) {
        const HardwareMode &m = kModes[i];
        assert(m.hz == expectedHz[i]);
        assert(findByHz(m.hz) == &m);
        assert(findByTimingId(m.timingId) == &m);

        const double actualHz = kIntfPclkHz / double(m.intfVsyncPeriod());
        const double errPct = std::fabs(actualHz - double(m.hz)) / double(m.hz) * 100.0;
        assert(errPct < 0.25);

        // PROG_FETCH_START must be strictly after active video end and strictly before VSYNC_PERIOD.
        assert(m.intfProgFetch() > m.intfDispVEnd());
        assert(m.intfProgFetch() < m.intfVsyncPeriod());

        // IOAV timing descriptor check
        uint8_t data[80] = {};
        fillIoavTimingData(data, kPanelWidth, kPanelHeight, m.hz);
        assert(rd32(data, 8) == kPanelWidth);
        assert(rd32(data, 40) == kPanelHeight);
        assert(rd32(data, 56) == (m.hz << 16));
        const uint64_t pclk64 = uint64_t(rd32(data, 4)) * uint64_t(rd32(data, 36)) * uint64_t(m.hz);
        assert(pclk64 < 0x80000000ull && rd32(data, 68) == uint32_t(pclk64));

        std::printf("  %3u Hz (id %u): htotal=%u vtotal=%u actual=%.3f Hz | "
                    "dsi_av=%08x dsi_tot=%08x | intf_hsync=%08x per=%08x vw=%08x dv=%08x-%08x pf=%08x\n",
                    m.hz, m.timingId, m.htotal(), m.vtotal(), actualHz,
                    m.dsiActiveV(), m.dsiTotal(),
                    m.intfHsyncCtl(), m.intfVsyncPeriod(), m.intfVsyncWidth(),
                    m.intfDispVStart(), m.intfDispVEnd(), m.intfProgFetch());
    }

    assert(findByHz(144) == nullptr && findByTimingId(999) == nullptr);
    std::puts("PASS Y700 60/90/120/165 Hz DFPS register table and IOAV timing encoding");
    return 0;
}
