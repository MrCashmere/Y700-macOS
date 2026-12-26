// SPDX-License-Identifier: BSD-2-Clause-Patent
// Exercise the production caller as well as powerOff/powerOn. Preserve the
// simulated controller and its registers over successive power collapses.
#include "ScanoutCycle.h"
namespace repeated {
struct Display : Model {
  bool loseDownAck = false;
  uint64_t inaccessible = 0, lostStore = 0, refusedStore = 0, corruptOnFlush = 0;
  unsigned badWrites = 0;
  bool failedRead = false;
#ifdef Y700_TM03
  static bool coefficient(uint64_t pa) {
    for (unsigned i = 0; i < 2; ++i) {
      const auto off = pa - (kMdp+kPipes[i].base);
      if (off == scale::kLutCtrl || (off >= 0xb00 && off <= 0xb80)) return true;
    }
    return false;
  }
#endif
  uint32_t rd(uint64_t pa) {
#ifdef Y700_TM03
    if (coefficient(pa)) violations.push_back("read a banked coefficient or swap command");
#endif
    if (pa == inaccessible) { failedRead = true; return ~0u; }
    const auto v = Model::rd(pa);
    return loseDownAck && pa == kDispCc + kCcGdscCfg ? v & ~kGdscCfgDown : v;
  }
  bool wr(uint64_t pa, uint32_t v, int link = -1) {
    if (failedRead) ++badWrites;
#ifdef Y700_TM03
    if (coefficient(pa) && (!branchOn(kCcMdp) || !branchOn(kCcMdpLut)))
      violations.push_back("coefficient write without MDP/LUT clocks");
#endif
    if (pa == refusedStore) return false;
    // A posted write reaches the bus but never latches in the controller.
    if (pa == lostStore && ((pa != kDsi[0]+kDsiCtrl && pa != kDsi[1]+kDsiCtrl) ||
                          (v & panel::kCtrlVideo))) return true;
    const bool written = Model::wr(pa,v,link);
    if (written && corruptOnFlush && pa == kMdp+kCtlBase+kCtlFlush) reg[corruptOnFlush] ^= 1;
    return written;
  }
} gColdIo;
Snapshot snapshot, *gColdSnap = &snapshot;
unsigned gColdDepth, gColdConfigured = kMdssDepth, gWakePending;
bool gColdOff, gColdSleepVote, gColdFailed, gSleepOn = true, gSleepExternalActive;
bool gSleepScanoutStopped, paused, freeze;
constexpr bool kOSBooleanTrue = true, kOSBooleanFalse = false;
constexpr int Sm8750MmOk = 0, Sm8750MmBusy = 1, Sm8750MmNoLevel = 2;
struct { unsigned addr = 1; } gColdMmcx;
y700::Cycle y7Cycle;
sleep_scanout::State gSleepState;
struct Service {
  void setProperty(const char *, unsigned, unsigned = 0) {}
} service, *gSleepSvc = &service;
struct Interface {
  uint32_t words[0x2000/4]{};
  uintptr_t getVirtualAddress() { return reinterpret_cast<uintptr_t>(words); }
} intf, *gSleepIntf = &intf;
void IODelay(uint32_t us) {
  gColdIo.delayUs(us);
  for (unsigned i=0;i<2;++i) {
    auto *r = intf.words + i * sleep_scanout::kIntfStride / 4;
    r[sleep_scanout::kIntfStatus/4] = r[sleep_scanout::kIntfTe/4];
    r[sleep_scanout::kIntfCountEn/4] = 1;
    if (!freeze || i == 0) ++r[sleep_scanout::kIntfFrames/4];
  }
}
void publishScanout(Service *) {}
void publishY700Ready(Service *) {}
void sleepProbeEnqueue(unsigned *) {}
void flipPanelEnd(bool blocked) { paused = blocked; }
void note(const char *, ...) {}
void coldCcNote(const char *) {}
void coldDsiNote(unsigned, const Report &) {}
unsigned activeRequests, bandwidthFailures;
int activeStatus;
int coldMmcx(bool sleep, uint32_t *) {
  if (sleep) return Sm8750MmOk;
  ++activeRequests;
  return activeStatus;
}
#ifdef Y700_TM03
bool y700_bw_sleep(bool stopped) {
  CHECK(!stopped);
  if (!bandwidthFailures) return true;
  --bandwidthFailures;
  return false;
}
#endif
bool sleepClockOpen(const char **) { return gColdIo.gdscOn() && gColdIo.branchOn(kCcAhb); }
#include "ColdActions.inc"

void reset(uint32_t parent) {
  activeRequests = bandwidthFailures = 0;
  activeStatus = Sm8750MmOk;
  gColdIo = {};
  boot(gColdIo, parent);
  gColdFailed = gColdOff = gColdSleepVote = freeze = false;
  gColdDepth = kMdssDepth;
  y7Cycle = {};
  intf = {};
}
void enter(unsigned seq) {
  // The upstream boot fixture initializes both interrupt words to zero.
  // Use distinct, nonzero values on every entry so stale snapshots are visible.
  gColdIo.reg[kMdp+kTopIntrEn] = 0x40u | (seq & 31);
  gColdIo.reg[kMdp+kTopIntr2En] = 0x200u | (seq & 7);
  gSleepState = {3, true, seq};
  paused = gSleepScanoutStopped = true;
  y7Cycle.pause(true);
  coldSleep(seq);
}
bool irqs(unsigned seq) {
  return gColdIo.get(kMdp+kTopIntrEn) == (0x40u | (seq & 31)) &&
         gColdIo.get(kMdp+kTopIntr2En) == (0x200u | (seq & 7));
}
void lostFeedback(uint32_t parent) {
  for (auto bad : {kDispCc+kCcGdscCfg,kDsiPhy[0]+kPhyStatus,kDsiPhy[1]+kPhyStatus,
                   kDsiPll[0]+kPllStatusOne,kDispCc+kCcPll[0]+kPllMode}) {
    reset(parent);
    enter(11);
    gColdIo.collapseMmcx();
    gColdIo.inaccessible = bad;
    sleepScanoutPostResume();
    CHECK(gColdIo.failedRead && !gColdIo.badWrites && paused && gColdFailed && !y7Cycle.rebuilds);
    noViolations(gColdIo);
  }
  for (auto bad : {kVbif+kVbifAxiHalt1,kDispCc+kCcGdscCfg}) {
    reset(parent);
    gColdIo.inaccessible = bad;
    enter(12);
    CHECK(!gColdOff && gColdFailed && y7Cycle.cancel(3,gSleepState,gColdOff,snapshot.depth,gColdFailed));
    sleepScanoutPostResume();
    CHECK(gColdIo.failedRead && !gColdIo.badWrites && paused && !y7Cycle.rebuilds);
  }
  for (auto bad : {kDsi[0]+kDsiCtrl,kDsi[1]+kDsiCtrl,kDsi[0]+kDsiTotal,kDsi[1]+kDsiTotal,
#ifdef Y700_TM03
                   kMdp+kIntfBase+kIntfStride+kIntfVsyncPeriod,kMdp+kIntfBase+2*kIntfStride+kIntfVsyncPeriod,
                   kMdp+kIntfBase+kIntfStride+kIntfHsyncCtl,kMdp+kIntfBase+2*kIntfStride+kIntfProgFetch,
#endif
                   kDsi[0]+kDsiActiveH,kDsi[1]+kDsiActiveV,kMdp+kTopIntrEn,kMdp+kTopIntr2En}) {
    reset(parent);
    enter(13);
    gColdIo.collapseMmcx();
    gColdIo.lostStore = bad;
    sleepScanoutPostResume();
    CHECK(paused && y7Cycle.unsafe && gColdFailed && !y7Cycle.rebuilds && !irqs(13));
    auto writes = gColdIo.stored.size();
    sleepScanoutPostResume();
    CHECK(gColdIo.stored.size() == writes);
    noViolations(gColdIo);
  }
}
#ifdef Y700_TM03
constexpr uint64_t baseCtl = kMdp + kCtlBase;
constexpr uint64_t vigBase(unsigned i) { return kMdp + kPipes[i].base; }

void restoreTwice(const PanelWords &expected, unsigned &seq, bool scaled) {
  auto &io = gColdIo;
  for (unsigned n = 0; n < 2; ++n) {
    enter(++seq);
    CHECK(gColdOff && gColdSleepVote && !gColdFailed);
    if (!gColdOff) return;
    io.collapseMmcx();
    auto &stores = io.stored;
    stores.clear();
    sleepScanoutPostResume();
    CHECK(!paused && !gColdOff && !gColdFailed && irqs(seq) && y7Cycle.rebuilds == seq);
    if (gColdFailed) return;
    for (auto [pa, value] : expected) CHECK(io.get(pa) == value);
    const auto flush = std::find(stores.begin(), stores.end(), baseCtl+kCtlFlush);
    CHECK(flush != stores.end() && (io.get(baseCtl+kCtlFlush) & 3) == 3);
    // Inspect the simulated write trace, never poll a banked LUT or its trigger.
    for (unsigned i = 0; i < 2; ++i) {
      const auto b = vigBase(i);
      const auto swap = std::find(stores.begin(), stores.end(), b+scale::kLutCtrl);
      CHECK(io.storesIn(b+0xb00, b+0xb84) == (scaled ? scale::kSepLutWords : 0));
      if (!scaled) { CHECK(swap == stores.end()); continue; }
      CHECK(swap < flush && io.get(b+scale::kLutCtrl) == scale::kLutSwap);
      CHECK(std::count(stores.begin(), stores.end(), b+scale::kLutCtrl) == 1);
      for (unsigned j = 0; j < scale::kSepLutWords; ++j) {
        const auto pa = b+0xb00+4*j;
        CHECK(std::find(stores.begin(), swap, pa) != swap && io.get(pa) == scale::kSepLut[0][j]);
      }
    }
    const auto count = stores.size();
    sleepScanoutPostResume();
    CHECK(stores.size() == count && y7Cycle.rebuilds == seq);
    noViolations(io);
  }
}

void restoreRates(uint32_t parent) {
  reset(parent);
  unsigned seq = 0;
  for (const auto &m : y700refresh::kModes) {
    // A consistency check on the generator, not an independent panel trace.
    unsigned matches = 0;
    for (const auto &spec : sm8750dpu::kModes) {
      if (spec.hz != m.hz) continue;
      ++matches;
      CHECK(spec.hfp == 2*m.hfp && spec.hsync == 2*y700refresh::kLinkHsync && spec.hbp == 2*y700refresh::kLinkHbp);
      CHECK(spec.vfp == m.vfp && spec.vsync == y700refresh::kLinkVsync && spec.vbp == m.vbp);
    }
    CHECK(matches == 1);
    // Both clocks, every rate, with no re-seeding between the two sleeps.
    restoreTwice(seedBoard(gColdIo, m), seq, false);
    restoreTwice(seedBoard(gColdIo, m, 1524, 2432, false, 6096), seq, true);
    restoreTwice(seedBoard(gColdIo, m, 1524, 2432, true), seq, true);
    for (unsigned i = 0; i < 2; ++i) {
      const auto b = vigBase(i);
      CHECK(gColdIo.get(b+0xa90) == (i ? 0x1d0bb5 : 0x1d0e85));
      CHECK(gColdIo.get(b+0xa10) == 0x199d0a && gColdIo.get(b+kYStride0) == 6144);
      CHECK(gColdIo.get(b+kSrc0Addr) == gColdIo.get(b+kSrc2Addr)+77824 && gColdIo.get(b+kYStride1) == 128);
    }
    restoreTwice(seedBoard(gColdIo, m, 1524, 2432, false, 6144), seq, true);
    restoreTwice(seedBoard(gColdIo, m, 1904, 3040, true), seq, false);
    restoreTwice(seedBoard(gColdIo, m, 1692, 2702, true), seq, true);
    restoreTwice(seedBoard(gColdIo, m, 952, 1520), seq, true);
    restoreTwice(seedBoard(gColdIo, m, 1904, 2432), seq, true);
    restoreTwice(seedBoard(gColdIo, m, 1524, 3040), seq, true);
    restoreTwice(seedBoard(gColdIo, m, 1904, 3040, false, 7680, smmu::slotIova(2)+64), seq, false);
  }
  CHECK(seq == 20*y700refresh::kModeCount);

  // Firmware may use different porches, raw DSI words and prefetch values.
  // Preserve each link's own defaults and a disabled native LUT clock.
  auto firmware = y700refresh::kModes[0];
  ++firmware.hfp;
  auto expected = seedBoard(gColdIo, firmware);
  for (unsigned i = 0; i < 2; ++i) {
    const auto b = kMdp + kIntfBase + kIntfStride*(i+1);
    expected[b+kIntfProgFetch] = firmware.intfVsyncPeriod() - (20+i)*firmware.htotal();
    expected[kDsi[i]+kDsiActiveH] = y700refresh::kDsiActiveH + 0x10001;
    expected[vigBase(i)+kYStride0] |= i << 16;
    // The per-half source selectors used in the flip fixture are valid too.
    const auto lm = kMdp + kLmBase + i*kLmStride;
    expected[lm+lmStage(5)+kLmFgSrcSel] = 0xc0c0;
    expected[lm+lmStage(0)+kLmFgSrcSel] = 0xc040u | i;
    expected[vigBase(i)+0xa20] = 0x02040204u + i;
    expected[vigBase(i)+kDangerLut] = ~0u; // data, not a control sentinel
    expected[vigBase(i)+kYStride1] = 128;
    expected[vigBase(i)+kSrc2Addr] = 0x14000000;
    expected[vigBase(i)+kOpMode] = scale::kPixelExtension;
    expected[vigBase(i)+0x108] = (3040u<<16) | 952;
  }
  for (auto [pa, value] : expected) gColdIo.reg[pa] = value;
  gColdIo.reg[kDispCc+kCcMdpLut] = kCbcrOff;
  restoreTwice(expected, seq, false);
}

void rejectedPanel() {
  enter(71);
  CHECK(!gColdOff && !gColdSleepVote && !snapshot.valid && gColdIo.gdscOn());
  CHECK(y7Cycle.cancel(3,gSleepState,gColdOff,snapshot.depth,gColdFailed));
  CHECK(gColdIo.stored.empty() && !gColdIo.badWrites);
  noViolations(gColdIo);
}

void invalidPanels(uint32_t parent) {
  auto &reg = gColdIo.reg;
  const auto &m = *y700refresh::findByHz(165);
  const auto left = vigBase(0), right = vigBase(1);
  for (auto [pa, value] : PanelWords{
         {baseCtl+kCtlPipeActive, 1u<<16}, {baseCtl+kCtlFetchActive, 1u<<16},
         {baseCtl+kCtlLayerActive, 1}, {baseCtl+kCtlIntfActive, 2}, {baseCtl+kCtlTop, 1u<<17},
         {kMdp+kLmBase+kLmStride+lmStage(5)+kLmFgSrcSel, 0xc041},
         {right+0xa10, 0}, {right+0xa00, 0x3003}, {right+kMultirect, 1},
         {left+kSrc0Addr, smmu::slotIova(1)+4096}, {right+kSrc2Addr, smmu::slotIova(1)+8192},
         {right+kYStride1, 64}, {right+kYStride0, 6096}, {right+kOpMode, 1u<<31},
         {right+kUnpack, 0x03020001}, {right+kSrcFormat, 0x236ff}, {kMdss+0x144, 0},
         {kDispCc+kCcMdpLut, kCbcrOff}, {kDispCc+kCcMdp, kCbcrOff},
         {kDsi[1]+kDsiTotal, m.dsiTotal()^1}, {kDsi[0]+kDsiActiveV, m.dsiActiveV()^1},
         {kMdp+kIntfBase+2*kIntfStride+kIntfVsyncPeriod, m.intfVsyncPeriod()+1}}) {
    reset(parent);
    seedBoard(gColdIo,m,1524,2432,true);
    CHECK(reg[pa] != value);
    reg[pa] = value;
    rejectedPanel();
  }
  reset(parent);
  seedBoard(gColdIo,m,1524,2432);
  reg[left+0xa04] = reg[right+0xa04] = 0;
  rejectedPanel();
  reset(parent);
  seedBoard(gColdIo,m,1524,2432);
  reg[right+kOpMode] |= ubwc::kOpModeDecompress;
  rejectedPanel();
  reset(parent);
  reg[right+kSrcXy] = 0;
  rejectedPanel();
  // Perfectly symmetric and internally consistent QSEED values alone do
  // not prove that the plane meets the pitch, slot and seam constraints.
  for (auto pitch : {6080u, 6112u}) {
    reset(parent);
    seedBoard(gColdIo, m, 1524, 2432, false, pitch);
    rejectedPanel();
  }
  for (bool tiled : {false, true}) {
    reset(parent);
    seedBoard(gColdIo, m, tiled ? 1890 : 1902, tiled ? 3040 : 3037, tiled);
    rejectedPanel();
    reset(parent);
    seedBoard(gColdIo, m, 1524, 2432, tiled, 0, smmu::slotIova(2)-4096);
    rejectedPanel();
  }
}

enum class Fault { captureRead, resumeRead, lost, refused };
void panelFault(uint32_t parent, bool scaled, bool tiled, uint64_t pa, Fault fault) {
  const auto before = gFailures;
  reset(parent);
  auto &io = gColdIo;
  seedBoard(io, *y700refresh::findByHz(165), scaled ? 1524 : 1904, scaled ? 2432 : 3040, tiled);
  if (!scaled && !tiled) {
    // Even with QSEED bypassed, the boot loader can select explicit extensions.
    for (unsigned i = 0; i < 2; ++i) {
      io.reg[vigBase(i)+kOpMode] = scale::kPixelExtension;
      io.reg[vigBase(i)+0x108] = (3040u<<16) | 952;
    }
  }
  const auto saved = io.get(pa);
  if (fault == Fault::captureRead) {
    io.inaccessible = pa;
    rejectedPanel();
    CHECK(io.failedRead);
  } else {
    enter(72);
    CHECK(gColdOff && gColdSleepVote && !gColdFailed);
    io.collapseMmcx();
    io.stored.clear();
    if (fault == Fault::resumeRead) io.inaccessible = pa;
    if (fault == Fault::refused) io.refusedStore = pa;
    if (fault == Fault::lost) {
      // Simulate a stale shadow even where a good write would be zero.
      if (Model::mdss(pa) && io.get(pa) == saved) io.reg[pa] = saved ^ 1u;
      io.lostStore = pa;
    }
    sleepScanoutPostResume();
    CHECK(paused && gColdFailed && y7Cycle.unsafe && !y7Cycle.rebuilds && !irqs(72));
    CHECK(!io.badWrites && !std::count(io.stored.begin(), io.stored.end(), baseCtl+kCtlFlush));
    if (fault == Fault::resumeRead) CHECK(io.failedRead);
    if (fault == Fault::lost) CHECK(io.get(pa) != saved);
    if (fault == Fault::refused && (pa == vigBase(1)+0xb40 || pa == vigBase(1)+0xb80))
      CHECK(!std::count(io.stored.begin(), io.stored.end(), vigBase(0)+scale::kLutCtrl));
    const auto count = io.stored.size();
    sleepScanoutPostResume();
    CHECK(io.stored.size() == count && !y7Cycle.rebuilds);
    noViolations(io);
  }
  if (before != gFailures)
    std::fprintf(stderr, "panel fault at %#llx, scaled %d tiled %d fault %d\n",
                 (unsigned long long)pa, scaled, tiled, int(fault));
}

// Use the real cursor programmer. Clipping gives nonzero SRC_XY and an
// offset within a nonzero cursor slot, across the two mixer halves.
void restoreCursor(uint32_t parent, const std::map<uint64_t,uint32_t> &base) {
  const auto ctl = kMdp+kCtlBase, pipe = kMdp+kPipes[8].base;
  const auto lm = kMdp+kLmBase+kLmStride+lmStage(cursor::kStage);
  const uint64_t dropped[] = {pipe+kSrc0Addr, pipe+kSrcSize, pipe+kYStride0, pipe+kSrcXy,
                              pipe+kOutSize, pipe+kOutXy, pipe+kSrcFormat, lm+kLmFgSrcSel};
  for (unsigned trial = 0; trial < 6 + sizeof(dropped)/sizeof(*dropped); ++trial) {
    reset(parent);
    auto &io = gColdIo;
    io.reg = base;
    auto &reg = io.reg;
    struct Writer {
      uint32_t rd(uint64_t pa) { return gColdIo.get(pa); }
      void wr(uint64_t pa,uint32_t v) { gColdIo.reg[pa] = v; }
    } writer;
    cursor::Target target{};
    const auto address = smmu::cursorSlotIova(3)+64;
    target.half[0] = {true,address,320,4,6,922,2992,52,48};
    cursor::program(writer,ctl,{},true,target,{});
    if (trial == 1) reg[ctl+kCtlFetchActive] &= ~cursor::kFetchBit[0];
    if (trial == 2) reg[pipe+kSrc0Addr] = smmu::cursorSlotIova(smmu::kCursorSlots)-16;
    if (trial == 3) reg[pipe+kOutXy] += 1u<<16;
    if (trial == 4) reg[lm+kLmFgSrcSel] = cursor::kNoSource;
    enter(11);
    if (trial && trial < 5) {
      CHECK(!gColdOff && !snapshot.valid && io.gdscOn());
      CHECK(y7Cycle.cancel(3,gSleepState,gColdOff,snapshot.depth,gColdFailed));
      noViolations(io);
      continue;
    }
    CHECK(gColdOff && gColdSleepVote && !gColdFailed);
    io.collapseMmcx();
    if (trial == 5) io.refusedStore = pipe+kSrc0Addr;
    if (trial >= 6) io.lostStore = dropped[trial-6];
    io.stored.clear();
    sleepScanoutPostResume();
    noViolations(io);
    const auto flush = std::find(io.stored.begin(),io.stored.end(),ctl+kCtlFlush);
    if (trial) {
      CHECK(paused && gColdFailed && !y7Cycle.rebuilds && flush == io.stored.end());
      const auto writes = io.stored.size();
      sleepScanoutPostResume();
      CHECK(paused && gColdFailed && io.stored.size() == writes);
      continue;
    }
    CHECK(!paused && !gColdFailed && irqs(11) && y7Cycle.rebuilds == 1);
    CHECK(flush != io.stored.end() && std::find(io.stored.begin(),flush,pipe+kSrc0Addr) != flush);
    CHECK(io.get(pipe+kSrc0Addr) == address && io.get(pipe+kYStride0) == 320);
    CHECK(io.get(pipe+kSrcXy) == target.half[0].srcXy() && io.get(pipe+kOutXy) == target.half[0].outXy());
    CHECK(io.get(lm+kLmFgSrcSel) == cursor::kSideSource[0]);
    CHECK((io.get(ctl+kCtlFetchActive) & io.get(ctl+kCtlPipeActive) & cursor::kFetchBit[0]) != 0);
    // A valid pre-flush shadow can still disagree after scanout starts.
    for (auto pa : dropped) {
      const auto count = io.stored.size();
      io.reg[pa] ^= 1;
      CHECK(!cold::interruptsOn(io,snapshot) && io.stored.size() == count);
      io.reg[pa] ^= 1;
    }
  }
}

void restoreScale(uint32_t parent) {
  for (bool zoom : {false,true}) for (bool tiled : {false,true}) {
    reset(parent);
    seedBoard(gColdIo, *y700refresh::findByHz(165), zoom ? 1524 : 1904, zoom ? 2432 : 3040, tiled);
    const auto original = gColdIo.reg;
    restoreCursor(parent,original);
  }
  const auto stable = [parent](uint64_t pa, bool scaled = true, bool tiled = true) {
    for (auto fault : {Fault::captureRead, Fault::resumeRead, Fault::lost})
      panelFault(parent, scaled, tiled, pa, fault);
  };
  for (unsigned i = 0; i < 2; ++i) {
    const auto b = vigBase(i), lm = kMdp + kLmBase + i*kLmStride;
    for (auto off : scale::kRegs) stable(b+off);
    for (auto word : ubwc::kPipeWords) stable(b+word.offset);
    for (auto off : {kSrc0Addr,kSrc2Addr,kYStride0,kYStride1,kSrcFormat,kMultirect,kOutSize,kOutXy})
      stable(b+off);
    for (auto off : {kSrc0Addr,kYStride0,kSrcFormat,kOpMode,kUnpack,kOutXy,kSrcXy,kOutSize,kSrcSize,0xa04u}) {
      stable(b+off, false, false);
      stable(b+off, true, false);
    }
    stable(b+kSrc2Addr, false, true);
    stable(b+0x108, false, false);
    stable(b+kQosCtrl);
    for (auto off : {kCreqLut0,kCreqLut1,kSrc2Addr,kYStride1,kDangerLut,kSafeLut})
      panelFault(parent, false, false, b+off, Fault::lost);
    stable(lm+kLmOutSize);
    for (auto off : {kLmFgSrcSel,kLmBlendOp,kLmConstAlpha}) stable(lm+lmStage(5)+off);
    for (auto off : {kIntfHsyncCtl,kIntfVsyncPeriod,kIntfVsyncWidth,kIntfDispVStart,kIntfDispVEnd,kIntfProgFetch,kIntfConfig})
      stable(kMdp+kIntfBase+(1+i)*kIntfStride+off);
    for (auto fault : {Fault::captureRead, Fault::resumeRead}) panelFault(parent,true,false,b+0xa00,fault);
    for (auto off : {0xb00u, 0xb40u, 0xb80u, scale::kLutCtrl}) panelFault(parent,true,true,b+off,Fault::refused);
  }
  for (auto word : ubwc::kMdssWords) stable(kMdss+word.offset);
  stable(kGcc+kGccDispHfAxi);
  for (auto off : {kCtlDscFlush,kCtlIntfFlush,kCtlDspp0Flush})
    panelFault(parent,true,true,baseCtl+off,Fault::refused);
  for (auto off : {kCtlPipeActive,kCtlFetchActive,kCtlLayerActive,kCtlIntfActive,kCtlIntfMaster,kCtlDscActive,kCtlTop})
    stable(baseCtl+off);
  for (auto off : {kCcMdp, kCcMdpLut, kCcVsync, kRcgCmd[kRcgMdp]+4, kCcPll[0]+0x10, kCcPll[0]+0x14})
    stable(kDispCc+off);
  // An initially correct shadow is not enough if the value changes on flush.
  for (auto bad : {vigBase(1)+kSrc0Addr, vigBase(0)+0xa90, vigBase(0)+kOpMode,
                   vigBase(1)+kSrc2Addr, kMdp+kIntfBase+2*kIntfStride+kIntfVsyncPeriod}) {
    reset(parent);
    seedBoard(gColdIo, *y700refresh::findByHz(165), 1524, 2432, true);
    enter(73);
    CHECK(gColdOff && gColdSleepVote);
    gColdIo.collapseMmcx();
    gColdIo.corruptOnFlush = bad;
    sleepScanoutPostResume();
    CHECK(gColdIo.get(baseCtl+kCtlFlush) && !irqs(73) && paused && gColdFailed && !y7Cycle.rebuilds);
    noViolations(gColdIo);
  }
  if (parent) {
    stable(kDispCc+kRcgCmd[kRcgAhb]+4);
    stable(kDispCc+kCcPll[1]+0x14);
  }
}
#endif
void exercise() {
  for (auto parent : {kAhbOnXo,kAhbOnPll1}) {
#ifdef Y700_TM03
    restoreRates(parent);
#endif
    lostFeedback(parent);
#ifdef Y700_TM03
    invalidPanels(parent);
    restoreScale(parent);
    for (auto status : {Sm8750MmOk, Sm8750MmBusy, Sm8750MmNoLevel}) {
      for (unsigned drops : {0u,1u,2u}) {
        reset(parent);
        enter(14);
        CHECK(gColdOff && gColdSleepVote);
        gColdIo.collapseMmcx();
        activeStatus = status;
        bandwidthFailures = drops;
        const auto before = gColdIo.stored.size();
        const bool blocked = drops == 2 || status != Sm8750MmOk;
        sleepScanoutPostResume();
        CHECK(!bandwidthFailures && paused == blocked && gColdFailed == blocked && y7Cycle.unsafe == blocked);
        CHECK(!gColdSleepVote && activeRequests == 1);
        if (blocked) CHECK(gColdIo.stored.size() == before && !y7Cycle.rebuilds);
        else CHECK(!gColdOff && irqs(14) && y7Cycle.rebuilds == 1);
        const auto after = gColdIo.stored.size();
        sleepScanoutPostResume();
        CHECK(activeRequests == 1 && paused == blocked && gColdIo.stored.size() == after);
        noViolations(gColdIo);
      }
    }
#endif
    reset(parent);
    for (unsigned n=1;n<=128;++n) {
      enter(n);
      CHECK(gColdOff && gColdSleepVote && !gColdFailed && !gColdIo.gdscOn());
      if (!gColdOff) break;
      gColdIo.collapseMmcx();
      sleepScanoutPostResume();
      CHECK(!paused && !gColdOff && !gColdFailed && irqs(n) && y7Cycle.rebuilds == n);
      auto writes = gColdIo.stored.size();
      sleepScanoutPostResume();
      CHECK(gColdIo.stored.size() == writes && y7Cycle.rebuilds == n);
      if (gColdFailed) break;
    }
    noViolations(gColdIo);
    for (bool frozen : {false,true}) {
      reset(parent);
      gColdIo.loseDownAck = true;
      enter(9);
      CHECK(!gColdOff && gColdFailed && !y7Cycle.unsafe && gColdIo.gdscOn() && !irqs(9));
      CHECK(y7Cycle.cancel(3,gSleepState,gColdOff,snapshot.depth,gColdFailed));
      freeze = frozen;
      sleepScanoutPostResume();
      CHECK(irqs(9) == !frozen);
      CHECK(paused == frozen && !y7Cycle.rebuilds);
      auto writes = gColdIo.stored.size();
      sleepScanoutPostResume();
      CHECK(gColdIo.stored.size() == writes);
      noViolations(gColdIo);
    }
    for (uint64_t bad : {kDsi[0]+kDsiCtrl, kDsi[1]+kDsiCtrl, kDsiPhy[0]+kPhyCtrl0,
#ifdef Y700_TM03
                         kMdp+kIntfBase+kIntfStride+kIntfVsyncPeriod, kMdp+kIntfBase+2*kIntfStride+kIntfVsyncPeriod,
#endif
                         kDsiPhy[1]+kPhyCtrl0, kDsiPll[0]+kPllStatusOne, kDispCc+kCcMdssGdsc}) {
      reset(parent);
      gColdIo.reg[bad] = ~0u;
      const char *why = nullptr;
      CHECK(!capture(gColdIo,kMdssDepth,snapshot,&why) && !snapshot.valid);
    }
  }
  std::printf("repeated cold path: two AHB parents, 256 collapses, lost down ACK, failed restart and invalid controls\n");
}
} // namespace repeated
