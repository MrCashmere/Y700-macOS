// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included inside sm8750dpu::cold, after Snapshot. Only stable configuration
// belongs here. A LUT bank switch and a CTL flush are commands.
namespace vig {
constexpr uint64_t ctl = kMdp + kCtlBase;
constexpr uint32_t half = kPanelWidth / 2, native = (kPanelHeight << 16) | half;
constexpr uint64_t pipe(unsigned i) { return kMdp + kPipes[i].base; }

inline uint32_t saved(const Snapshot &s, uint64_t pa) {
  for (unsigned k = 0; k < kDpu.n; ++k)
    if (kMdss + kDpu.off[k] == pa) return s.dpu[k];
  return ~0u;
}

inline bool running(uint32_t branch) {
  return (branch & kCbcrEnable) && (branchOn(branch) || branchHwGated(branch));
}

// DpuFlip gives both halves the same plane origin. The right half's
// displacement belongs in SRC_XY. Guard against wrapping into another slot.
inline bool fits(uint64_t base, uint64_t bytes) {
  if (base < smmu::kWindowBase || base >= smmu::slotIova(smmu::kSlots)) return false;
  const auto offset = (base - smmu::kWindowBase) % smmu::kSlotBytes;
  return offset + bytes + 4096 <= smmu::kSlotBytes - smmu::kGuardPages * 4096ull;
}

template<class Read>
bool layout(Read read, uint32_t width, uint32_t height, bool scaled) {
  const uint32_t pixels = read(pipe(0) + kSrc0Addr), pitch = read(pipe(0) + kYStride0) & 0xffffu;
  const uint32_t format = read(pipe(0) + kSrcFormat);
  const bool tiled = (format & ubwc::kFormatFrameMask) == ubwc::kFormatFrameUbwc;
  const bool splash = inSplash(pixels);
  // The board's splash can have per-pixel alpha. Flipped surfaces clear it.
  if (format != (0x236ffu | (tiled ? ubwc::kFormatFrameUbwc : 0u)) &&
      !(splash && format == 0x237ffu)) return false;
  if (scaled && !y700frame::panelUpscale(width, height)) return false;
  const auto image = tiled ? y700frame::native(width, height) : y700frame::Image{};
  if (splash) {
    if (scaled || tiled || pitch != kSplashStride || pixels % 4 ||
        pixels + uint64_t(height)*pitch > kSplash + kSplashBytes) return false;
  } else if (tiled) {
    if (!image.tiled() || (scaled && !y700frame::panelUpscale(width, height, image.bytes)) ||
        pitch != image.pitch || pixels < image.flagsBytes || pixels % 4096 ||
        !fits(pixels - image.flagsBytes, image.bytes)) return false;
    for (auto w : ubwc::kMdssWords)
      if (read(kMdss + w.offset) != w.value) return false;
  } else {
    const bool compact = scaled && pitch == 4*width && !(pitch % 16);
    if (pitch < 4*width || (pitch % 64 && !compact) || pixels % 64 ||
        !fits(pixels, uint64_t(height-1)*pitch + 4*width)) return false;
  }
  for (unsigned i = 0; i < 2; ++i) {
    const auto b = pipe(i);
    const uint32_t op = read(b + kOpMode);
    if (op == ~0u || bool(op & ubwc::kOpModeDecompress) != tiled || (read(b + kMultirect) & 1u) ||
        read(b + kQosCtrl) == ~0u ||
        read(b + kSrcFormat) != format || read(b + kSrc0Addr) != pixels || (read(b + kYStride0) & 0xffffu) != pitch)
      return false;
    if (!scaled && (op & scale::kPixelExtension)) {
      for (unsigned c = 0; c < 3; ++c)
        for (unsigned k = 0; k < 3; ++k)
          if (read(b + 0x100 + 0x10*c + 4*k) == ~0u) return false;
    }
    if (tiled) {
      if (read(b + kSrc2Addr) != pixels - image.flagsBytes || read(b + kYStride1) != image.flagsPitch)
        return false;
      for (auto w : ubwc::kPipeWords)
        if (read(b + w.offset) != w.value) return false;
    } else if (read(b + kUnpack) != 0x03020001u || read(b + kFetchConfig) == ~0u ||
               read(b + kCdpCntl) == ~0u || read(b + kUbwcStatic) == ~0u) return false;
  }
  return true;
}

template<class Read>
bool timing(const Snapshot &s, Read read) {
  // The two halves share a raster. Preserve the firmware's actual timing,
  // including its per-link fetch configuration, without assuming a mode ID.
  constexpr uint32_t dsi[] = {kDsiTotal, kDsiActiveH, kDsiActiveV};
  for (auto off : dsi)
    if (s.dsiWord(0, off) != s.dsiWord(1, off)) return false;
  constexpr uint64_t left = kMdp + kIntfBase + kIntfStride, right = left + kIntfStride;
  constexpr uint32_t fields[] = {kIntfHsyncCtl, kIntfVsyncPeriod, kIntfVsyncWidth,
                                 kIntfDispVStart, kIntfDispVEnd, kIntfProgFetch, kIntfConfig};
  for (auto off : fields) {
    const auto a = read(left + off), b = read(right + off);
    if (a == ~0u || b == ~0u) return false;
    if (off != kIntfProgFetch && off != kIntfConfig && a != b) return false;
  }
  return true;
}

template<class Read>
bool matches(const Snapshot &s, Read read) {
  // Only VIG0/1 carry the panel. The low DMA bits are independent.
  if ((read(ctl + kCtlPipeActive) & ~0x3fu) != 0x30000u ||
      (read(ctl + kCtlFetchActive) & ~0x3fu) != 0x30000u ||
      read(ctl + kCtlLayerActive) != 3 || (read(ctl + kCtlTop) & (1u << 17)) ||
      read(ctl + kCtlIntfActive) != slices::kIntfFlushDsi ||
      read(ctl + kCtlIntfMaster) == ~0u || read(ctl + kCtlDscActive) == ~0u ||
      read(ctl + kCtlMerge3dActive) == ~0u) return false;
  const uint32_t size = read(pipe(0) + kSrcSize);
  const bool scaled = size != native;
  unsigned sources[2] = {};
  for (unsigned i = 0; i < 2; ++i) {
    const auto lm = kMdp + kLmBase + i*kLmStride;
    if (read(lm + kLmOutSize) != native || read(lm + kLmOpMode) == ~0u) return false;
    // Find the actual base stage, independent of overlays and stage number.
    for (unsigned st = 0; st < kLmStages; ++st) {
      const auto pa = lm + lmStage(st) + kLmFgSrcSel;
      const auto sel = saved(s, pa);
      unsigned mask = 0;
      for (unsigned side = 0; side < 2; ++side) {
        unsigned rect = 0;
        const int p = stagedPipe(sel, side, &rect);
        if (p >= 0 && p < 2 && !rect) mask |= 1u << p;
      }
      if (!mask) continue;
      sources[i] |= mask;
      const auto stage = lm + lmStage(st);
      if (read(pa) != sel || read(stage + kLmBlendOp) == ~0u || read(stage + kLmConstAlpha) == ~0u)
        return false;
    }
    const auto b = pipe(i);
    if (!scaled && (read(b + kSrcSize) != native || read(b + kSrcXy) != i*half ||
                    read(b + kOutSize) != native || read(b + kOutXy) != i*half || (read(b + 0xa04) & 1u)))
      return false;
  }
  // The board stages both sources on both mixers. Per-half staging is
  // also coherent, but losing only one selector of a split pair is not.
  if (!((sources[0] == 3 && sources[1] == 3) || (sources[0] == 1 && sources[1] == 2))) return false;
  const uint32_t w = 2*(size & 0xffffu), h = size >> 16;
  if (!layout(read, w, h, scaled)) return false;
  return !scaled || (running(s.mdpLut) && panelScale::matches(read, w, h));
}

// The hardware may hold a different, independently valid frame. Compare
// every active word with the captured image before flush and after start.
// Stop touching MMIO on the first difference, even inside the QSEED planner.
template<class Read>
bool restored(const Snapshot &s, Read read) {
  bool same = true;
  const auto checked = [&](uint64_t pa) {
    if (!same) return ~0u;
    const auto expected = saved(s, pa);
    same = read(pa, expected) == expected;
    return same ? expected : ~0u;
  };
  if (!timing(s, checked) || !matches(s, checked)) return false;
  // Raw QoS data and the boot defaults of unused linear metadata planes
  // have no universal reset value. Require exact preservation only.
  constexpr uint32_t data[] = {kDangerLut, kSafeLut, kCreqLut0, kCreqLut1, kSrc2Addr, kYStride1};
  for (unsigned i = 0; i < 2; ++i)
    for (auto off : data) checked(pipe(i) + off);
  return same;
}
} // namespace vig
