// SPDX-License-Identifier: BSD-2-Clause-Patent
// Model the Y700 board instead of treating the generic four-VIG register
// pattern as a panel. The mode is test input, never a firmware whitelist.
#include "refresh_table.h"
#include "DpuScale.h"
#include "DpuSmmu.h"
#include "DpuUbwc.h"
#include "Layout.h"

using PanelWords = std::map<uint64_t, uint32_t>;
static PanelWords seedTiming(Model &io, const y700refresh::HardwareMode &m) {
  PanelWords words;
  for (unsigned i = 0; i < 2; ++i) {
    const auto b = kMdp + kIntfBase + kIntfStride*(i+1);
    words[b+kIntfConfig] = 1u << 31;
    words[b+kIntfHsyncCtl] = m.intfHsyncCtl();
    words[b+kIntfVsyncPeriod] = m.intfVsyncPeriod();
    words[b+kIntfVsyncWidth] = m.intfVsyncWidth();
    words[b+kIntfDispVStart] = m.intfDispVStart();
    words[b+kIntfDispVEnd] = m.intfDispVEnd();
    words[b+kIntfProgFetch] = m.intfProgFetch();
    words[kDsi[i]+kDsiActiveH] = y700refresh::kDsiActiveH;
    words[kDsi[i]+kDsiActiveV] = m.dsiActiveV();
    words[kDsi[i]+kDsiTotal] = m.dsiTotal();
  }
  for (auto [pa, value] : words) io.reg[pa] = value;
  return words;
}

// Seed before any overlays. Leave the model's power and time intact so that
// callers can switch rates and surfaces between successive collapses.
static PanelWords seedBoard(Model &io, const y700refresh::HardwareMode &m,
                            uint32_t w = 1904, uint32_t h = 3040, bool tiled = false,
                            uint32_t pitch = 0, uint32_t base = 0) {
  auto words = seedTiming(io, m);
  constexpr uint64_t ctl = kMdp + kCtlBase;
  words[ctl+kCtlTop] = 0xf0000000;
  words[ctl+kCtlPipeActive] = words[ctl+kCtlFetchActive] = 0x30000;
  words[ctl+kCtlLayerActive] = 3;
  words[ctl+kCtlIntfActive] = slices::kIntfFlushDsi;
  words[ctl+kCtlIntfMaster] = slices::kDsiIntfMaster;
  const bool scaled = w != 1904 || h != 3040;
  const auto image = tiled ? y700frame::native(w, h) : y700frame::Image{};
  if (!base) base = scaled || tiled ? smmu::slotIova(1)+4096 : uint32_t(kSplash);
  if (!pitch) pitch = tiled ? image.pitch : (w*4+63) & ~63u;
  if (tiled)
    for (auto word : ubwc::kMdssWords) words[kMdss + word.offset] = word.value;
  for (unsigned i = 0; i < 2; ++i) {
    const auto lm = kMdp + kLmBase + i*kLmStride;
    const auto b = kMdp + kPipes[i].base;
    io.reg[b+0xa00] = scale::kQseed4Version;
    words[lm+kLmOutSize] = (3040u<<16) | 952;
    words[lm+kLmOpMode] = i << 31;
    words[lm+lmStage(5)+kLmFgSrcSel] = 0x4140;
    words[lm+lmStage(5)+kLmBlendOp] = 0;
    words[lm+lmStage(5)+kLmConstAlpha] = 0x03ff0000;
    for (auto off : scale::kRegs) words[b+off] = 0;
    words[b+kOutXy] = words[b+kSrcXy] = 952*i;
    words[b+kOutSize] = words[b+kSrcSize] = (3040u<<16) | 952;
    words[b+kSrc0Addr] = base + uint32_t(image.flagsBytes);
    words[b+kSrc2Addr] = tiled ? base : 0;
    words[b+kYStride0] = pitch;
    words[b+kYStride1] = image.flagsPitch;
    words[b+kSrcFormat] = (base == kSplash ? 0x237ffu : 0x236ffu) | (tiled ? ubwc::kFormatFrameUbwc : 0);
    words[b+kUnpack] = 0x03020001;
    words[b+kMultirect] = 0;
    words[b+kFetchConfig] = 0x87;
    words[b+kQosCtrl] = 1;
    words[b+kDangerLut] = 0x3ffff;
    words[b+kSafeLut] = 0xfe00;
    words[b+kUbwcStatic] = 0xc0000101;
    words[b+kCdpCntl] = 9;
    words[b+kCreqLut0] = 0x22335777;
    words[b+kCreqLut1] = 0x00112222;
    if (scaled) {
      scale::Saved dst{};
      dst.x = i*952; dst.w = 952; dst.h = 3040;
      struct Writer {
        PanelWords &reg;
        void wr(uint64_t pa, uint32_t value) { reg[pa] = value; }
      } hw{words};
      CHECK(!scale::program(hw, b, dst, w,h,1904,3040,0,0));
    }
    if (tiled) {
      for (auto word : ubwc::kPipeWords) words[b + word.offset] = word.value;
      words[b+kOpMode] |= ubwc::kOpModeDecompress;
    }
  }
  for (auto [pa, value] : words) io.reg[pa] = value;
  return words;
}
