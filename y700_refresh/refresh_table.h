// SPDX-License-Identifier: BSD-2-Clause-Patent
// Y700 Gen 4 (TB322FU / elden) 60 / 90 / 120 / 165 Hz seamless DFPS timing table
// and macOS IOAVVideoTimingElement / timingID mapping.
//
// Hardware source of truth:
//   - device_info/live.dts: qcom,mdss_dsi_elden_nt36523_csot_3k_dsc_vid (phandle 0x72e)
//     qcom,mdss-dsi-pan-fps-update = "dfps_custom"
//     qcom,mdss-dsi-panel-clockrate = <0x2d381490> (constant across all modes)
//   - y700_display/dpu2_boot.txt: live 120 Hz INTF1/INTF2 & DSI0/DSI1 register snapshot
//   - vendor_boot_a/lib/modules/msm_drm.ko: sde_hw_intf_setup_timing_engine,
//     programmable_fetch_get_num_lines, dsi_ctrl_hw_cmn_set_video_timing,
//     dsi_ctrl_hw_cmn_set_timing_db, ctl_hw_flush_cfg_tbl_v1
#pragma once
#include <stdint.h>
#ifdef Y700_TM03_PANEL_144
#include "ErhaiDpuBoard.h"
#endif

namespace y700refresh {

constexpr uint32_t kColorID = 100u;
constexpr uint32_t kMinRefreshHz = 60u;
constexpr uint32_t kMaxRefreshHz = 165u;
constexpr uint32_t kDefaultRefreshHz = 120u;

// Per-link fixed DSC-compressed INTF/DSI geometry (verified against live dpu2_boot.txt).
constexpr uint32_t kLinkHsync = 16u;
constexpr uint32_t kLinkHbp = 16u;
constexpr uint32_t kLinkActiveH = 254u;   // compressed INTF/DSI clocks per link
constexpr uint32_t kLinkVsync = 4u;
constexpr uint32_t kLinkVactive = 3040u;

// Uncompressed full-panel active resolution.
constexpr uint32_t kPanelWidth = 1904u;
constexpr uint32_t kPanelHeight = 3040u;

// Constant DSI video timing registers across all DFPS modes.
constexpr uint32_t kDsiActiveH = ((kLinkHsync + kLinkHbp + kLinkActiveH) << 16) | (kLinkHsync + kLinkHbp); // 0x011e0020
constexpr uint32_t kDsiActiveHsync = kLinkHsync << 16;   // 0x00100000
constexpr uint32_t kDsiVsyncHpos = 0x00000000u;
constexpr uint32_t kDsiVsyncVpos = kLinkVsync << 16;     // 0x00040000

// SM8750 DPU 12.0 prefill requirement scaled to max DFPS 165 Hz: 25 * 165 / 60 = 68 lines.
constexpr uint32_t kPrefillLines165 = 68u;

struct HardwareMode {
    uint32_t hz;
    uint32_t timingId;
    uint32_t score;
    uint32_t vfp;
    uint32_t vbp;
    uint32_t hfp;

    constexpr uint32_t htotal() const { return kLinkHsync + kLinkHbp + kLinkActiveH + hfp; }
    constexpr uint32_t vtotal() const { return kLinkVsync + vbp + kLinkVactive + vfp; }

    // DSI0/DSI1 per-link registers
    constexpr uint32_t dsiActiveV() const {
        const uint32_t vstart = kLinkVsync + vbp;
        const uint32_t vend = vstart + kLinkVactive;
        return (vend << 16) | vstart;
    }
    constexpr uint32_t dsiTotal() const {
        return ((vtotal() - 1u) << 16) | (htotal() - 1u);
    }

    // INTF1/INTF2 registers (skew = 0)
    constexpr uint32_t intfHsyncCtl() const { return (htotal() << 16) | kLinkHsync; }
    constexpr uint32_t intfVsyncPeriod() const { return vtotal() * htotal(); }
    constexpr uint32_t intfVsyncWidth() const { return kLinkVsync * htotal(); }
    constexpr uint32_t intfDispVStart() const { return (kLinkVsync + vbp) * htotal(); }
    constexpr uint32_t intfDispVEnd() const { return (kLinkVsync + vbp + kLinkVactive) * htotal() - 1u; }

    // Matches msm_drm.ko programmable_fetch_get_num_lines + sde_encoder_phys_vid_setup_timing_engine:
    // with SDE_MDP_FETCH_START_IN_H_TOTAL (+1 line):
    //   when vsync + vbp >= prefill (68): fetch_lines = 2 -> start = htotal * (vtotal - 1) + 1
    //   otherwise: fetch_lines = min(vfp - 2, prefill - (vsync + vbp)) -> start = htotal * (vtotal - fetch_lines + 1) + 1
    constexpr uint32_t progFetchLines() const {
        const uint32_t pre = kLinkVsync + vbp;
        if (pre >= kPrefillLines165) return 2u;
        const uint32_t need = kPrefillLines165 - pre;
        const uint32_t maxLines = vfp > 2u ? (vfp - 2u) : 2u;
        return need > maxLines ? maxLines : need;
    }
    constexpr uint32_t intfProgFetch() const {
        return htotal() * (vtotal() - progFetchLines() + 1u) + 1u;
    }
};

static_assert(sizeof(HardwareMode) == 6 * sizeof(uint32_t));

#ifdef Y700_TM03_PANEL_144
// The board generator expresses horizontal porches over both DSI links.
// The elden GOP assigns ID 1000 + index and ranks the first timing highest.
constexpr unsigned kBoardModes = sizeof(sm8750dpu::kModes) / sizeof(sm8750dpu::kModes[0]);
static_assert(kBoardModes == 5);
static_assert([] {
    for (const auto &m : sm8750dpu::kModes)
        if (m.hfp % 2 || m.hsync != 2*kLinkHsync || m.hbp != 2*kLinkHbp || m.vsync != kLinkVsync)
            return false;
    return true;
}());
constexpr HardwareMode boardMode(unsigned index) {
    const auto &m = sm8750dpu::kModes[index];
    return {m.hz, 1000u + index, 1000u + kBoardModes - index, m.vfp, m.vbp, m.hfp / 2};
}
constexpr HardwareMode kModes[] = {boardMode(0), boardMode(1), boardMode(2), boardMode(3), boardMode(4)};
#else
// The four-rate I control keeps its original TimingElement IDs and scores.
constexpr HardwareMode kModes[] = {
    //  hz, timingId, score,  vfp,  vbp,  hfp
    {120u, 1000u, 1000u,   26u, 330u, 138u},
    { 60u, 1001u,  990u, 3426u, 330u, 138u},
    { 90u, 1002u,  995u,   26u,  50u, 330u},
    {165u, 1003u,  998u,   26u,  50u,  50u},
};
#endif
constexpr unsigned kModeCount = sizeof(kModes) / sizeof(kModes[0]);

constexpr const HardwareMode *findByHz(uint32_t hz) {
    for (unsigned i = 0; i < kModeCount; ++i)
        if (kModes[i].hz == hz) return &kModes[i];
    return nullptr;
}

constexpr const HardwareMode *findByTimingId(uint32_t timingId) {
    for (unsigned i = 0; i < kModeCount; ++i)
        if (kModes[i].timingId == timingId) return &kModes[i];
    return nullptr;
}

// Build an 80-byte IOAVVideoTimingData descriptor for macOS TimingElements.
// Uses clean uncompressed raster totals so htotal * vtotal * hz fits in uint32_t (< 2^31)
// while carrying the exact integer SyncRate (hz << 16).
inline void fillIoavTimingData(uint8_t out[80], uint32_t width, uint32_t height, uint32_t hz) {
    for (unsigned i = 0; i < 80; ++i) out[i] = 0;
    auto put32 = [&](unsigned off, uint32_t v) {
        out[off + 0] = uint8_t(v & 0xffu);
        out[off + 1] = uint8_t((v >> 8) & 0xffu);
        out[off + 2] = uint8_t((v >> 16) & 0xffu);
        out[off + 3] = uint8_t((v >> 24) & 0xffu);
    };
    const uint32_t hsync = 32u, hbp = 80u, hfp = 48u;
    const uint32_t vsync = 4u;
#ifdef Y700_TM03_PANEL_144
    const auto *mode = findByHz(hz);
    const uint32_t vbp = mode ? mode->vbp : 330u;
    // Preserve the existing synthetic IOAV raster at 60 Hz.
    const uint32_t vfp = mode && hz == 144u ? mode->vfp : 26u;
#else
    const uint32_t vbp = (hz == 90u || hz == 165u) ? 50u : 330u, vfp = 26u;
#endif
    const uint32_t htotal = width + hsync + hbp + hfp;
    const uint32_t vtotal = height + vsync + vbp + vfp;
    put32(4, htotal);
    put32(8, width);
    put32(12, hsync);
    put32(16, hbp);
    put32(20, hfp);
    put32(28, 1u);
    put32(36, vtotal);
    put32(40, height);
    put32(44, vsync);
    put32(48, vbp);
    put32(52, vfp);
    put32(56, hz << 16);
    put32(68, htotal * vtotal * hz);
}

// Compile-time verification against live TB322FU 120 Hz register dump (y700_display/dpu2_boot.txt).
static_assert(kDsiActiveH == 0x011e0020u);
static_assert(kDsiActiveHsync == 0x00100000u);
static_assert(kDsiVsyncVpos == 0x00040000u);
static_assert(kModes[0].hz == 120u);
static_assert(kModes[0].htotal() == 424u && kModes[0].vtotal() == 3400u);
static_assert(kModes[0].dsiActiveV() == 0x0d2e014eu);
static_assert(kModes[0].dsiTotal() == 0x0d4701a7u);
static_assert(kModes[0].intfHsyncCtl() == 0x01a80010u);
static_assert(kModes[0].intfVsyncPeriod() == 0x0015ff40u);
static_assert(kModes[0].intfVsyncWidth() == 0x000006a0u);
static_assert(kModes[0].intfDispVStart() == 0x00022930u);
static_assert(kModes[0].intfDispVEnd() == 0x0015d42fu);
static_assert(kModes[0].intfProgFetch() == 0x0015fd99u);

static_assert(findByHz(60)->htotal() == 424u && findByHz(60)->vtotal() == 6800u);
static_assert(findByHz(90)->htotal() == 616u && findByHz(90)->vtotal() == 3120u);
static_assert(findByHz(165)->htotal() == 336u && findByHz(165)->vtotal() == 3120u);
#ifdef Y700_TM03_PANEL_144
static_assert(kModes[1].hz == 165u && kModes[2].hz == 144u && kModes[3].hz == 90u && kModes[4].hz == 60u);
static_assert(kModes[2].htotal() == 336u && kModes[2].vtotal() == 3575u);
static_assert(kModes[2].intfVsyncPeriod() * 144u == kModes[1].intfVsyncPeriod() * 165u);
#else
static_assert(kModes[1].hz == 60u && kModes[2].hz == 90u && kModes[3].hz == 165u);
#endif

} // namespace y700refresh
