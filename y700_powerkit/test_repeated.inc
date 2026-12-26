// SPDX-License-Identifier: BSD-2-Clause-Patent
// Exercise the production caller as well as powerOff/powerOn. Preserve the
// simulated controller and its registers over successive power collapses.
#include "ScanoutCycle.h"
#ifdef Y700_TM03_PANEL_144
#include "refresh_table.h"
#endif
namespace repeated {
struct Display : Model {
  bool loseDownAck = false;
  uint64_t inaccessible = 0, lostStore = 0, refusedStore = 0;
  unsigned badWrites = 0;
  bool failedRead = false;
  uint32_t rd(uint64_t pa) {
    if (pa == inaccessible) { failedRead = true; return ~0u; }
    const auto v = Model::rd(pa);
    return loseDownAck && pa == kDispCc + kCcGdscCfg ? v & ~kGdscCfgDown : v;
  }
  bool wr(uint64_t pa, uint32_t v, int link = -1) {
    if (failedRead) ++badWrites;
    if (pa == refusedStore) return false;
    // A posted write reaches the bus but never latches in the controller.
    if (pa == lostStore && ((pa != kDsi[0]+kDsiCtrl && pa != kDsi[1]+kDsiCtrl) ||
                          (v & panel::kCtrlVideo))) return true;
    return Model::wr(pa,v,link);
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
#ifdef Y700_TM03_PANEL_144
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
#ifdef Y700_TM03_PANEL_144
void restoreRates(uint32_t parent) {
  reset(parent);
  unsigned seq = 0;
  for (const auto &m : y700refresh::kModes) {
    // The generated board header expresses horizontal porches across both links.
    unsigned matches = 0;
    for (const auto &spec : sm8750dpu::kModes) {
      if (spec.hz != m.hz) continue;
      ++matches;
      CHECK(spec.hfp == 2*m.hfp && spec.hsync == 2*y700refresh::kLinkHsync && spec.hbp == 2*y700refresh::kLinkHbp);
      CHECK(spec.vfp == m.vfp && spec.vsync == y700refresh::kLinkVsync && spec.vbp == m.vbp);
    }
    CHECK(matches == 1);
    std::map<uint64_t, uint32_t> timing;
    for (unsigned i = 0; i < 2; ++i) {
      const auto base = kMdp + kIntfBase + kIntfStride*(i+1);
      timing[base+kIntfHsyncCtl] = m.intfHsyncCtl();
      timing[base+kIntfVsyncPeriod] = m.intfVsyncPeriod();
      timing[base+kIntfVsyncWidth] = m.intfVsyncWidth();
      timing[base+kIntfDispVStart] = m.intfDispVStart();
      timing[base+kIntfDispVEnd] = m.intfDispVEnd();
      timing[base+kIntfProgFetch] = m.intfProgFetch();
      timing[kDsi[i]+kDsiActiveH] = y700refresh::kDsiActiveH;
      timing[kDsi[i]+kDsiActiveV] = m.dsiActiveV();
      timing[kDsi[i]+kDsiTotal] = m.dsiTotal();
    }
    for (auto [pa, value] : timing) gColdIo.reg[pa] = value;
    // The second sleep captures what the first recovery actually restored.
    for (unsigned repeat=0; repeat<2; ++repeat) {
      enter(++seq);
      CHECK(gColdOff && gColdSleepVote && !gColdFailed);
      gColdIo.collapseMmcx();
      sleepScanoutPostResume();
      CHECK(!paused && !gColdOff && !gColdFailed && irqs(seq) && y7Cycle.rebuilds == seq);
      for (auto [pa, value] : timing) CHECK(gColdIo.get(pa) == value);
    }
  }
  noViolations(gColdIo);
  CHECK(seq == 10);
}
#endif
#ifdef Y700_TM03
void restoreScale(uint32_t parent) {
  const uint64_t ctl = kMdp + kCtlBase;
  const uint64_t pair[] = {kMdp + kPipes[0].base, kMdp + kPipes[1].base};
  const uint32_t stable[] = {0xa04, 0xa10, 0xa20, 0xa90, kSrcXy, 0x100};
  for (unsigned mode = 0; mode < 19; ++mode) {
    reset(parent);
    auto &reg = gColdIo.reg;
    reg[ctl+kCtlPipeActive] = reg[ctl+kCtlFetchActive] = 0x30000;
    reg[ctl+kCtlLayerActive] = 3;
    for (unsigned i = 0; i < 2; ++i) {
      const auto b = pair[i];
      reg[b+kOutXy] = reg[b+kSrcXy] = 952*i;
      reg[b+kOutSize] = reg[b+kSrcSize] = (3040u<<16) | 952u;
      reg[b+0xa04] = 0;
      if (mode) {
        scale::Saved dst{};
        dst.x = i*952; dst.w = 952; dst.h = 3040;
        struct Writer {
          void wr(uint64_t pa,uint32_t value) { gColdIo.reg[pa] = value; }
        } hw;
        CHECK(!scale::program(hw,b,dst,1524,2432,1904,3040,0,0));
      }
    }
    if (mode == 2) reg[pair[1]+0xa10] = 0;
    if (mode >= 11 && mode < 17) gColdIo.inaccessible = pair[1]+stable[mode-11];
    if (mode == 17) reg[pair[0]+0xa04] = reg[pair[1]+0xa04] = 0;
    if (mode == 18) reg[ctl+kCtlFetchActive] = 1u << 16;
    enter(7);
    if (mode == 2 || mode >= 11) {
      CHECK(!gColdOff && !gColdSleepVote && !snapshot.valid && gColdIo.gdscOn());
      CHECK(y7Cycle.cancel(3,gSleepState,gColdOff,snapshot.depth,gColdFailed));
      noViolations(gColdIo);
      continue;
    }
    CHECK(gColdOff && gColdSleepVote && !gColdFailed);
    gColdIo.collapseMmcx();
    if (mode >= 5) gColdIo.lostStore = pair[1]+stable[mode-5];
    if (mode == 3) gColdIo.refusedStore = pair[0]+0xb40;
    if (mode == 4) gColdIo.refusedStore = pair[1]+scale::kLutCtrl;
    auto &stores = gColdIo.stored;
    stores.clear();
    sleepScanoutPostResume();
    const auto flush = std::find(stores.begin(),stores.end(),ctl+kCtlFlush);
    noViolations(gColdIo);
    if (mode >= 2) {
      CHECK(paused && gColdFailed && !y7Cycle.rebuilds && flush == stores.end());
      continue;
    }
    CHECK(!paused && !gColdFailed && irqs(7) && y7Cycle.rebuilds == 1 && flush != stores.end());
    for (unsigned i = 0; i < 2; ++i) {
      const auto b = pair[i];
      const auto swap = std::find(stores.begin(),stores.end(),b + scale::kLutCtrl);
      if (!mode) { CHECK(swap == stores.end()); continue; }
      CHECK(swap < flush && gColdIo.get(b+scale::kLutCtrl) == scale::kLutSwap);
      CHECK(gColdIo.get(b+0xa90) == (i ? 0x1d0bb5 : 0x1d0e85));
      for (unsigned j = 0; j < scale::kSepLutWords; ++j) {
        const auto pa = b + 0xb00 + 4*j;
        CHECK(std::find(stores.begin(),swap,pa) != swap && gColdIo.get(pa) == scale::kSepLut[0][j]);
      }
    }
  }
}
#endif
void exercise() {
  for (auto parent : {kAhbOnXo,kAhbOnPll1}) {
#ifdef Y700_TM03_PANEL_144
    restoreRates(parent);
#endif
    lostFeedback(parent);
#ifdef Y700_TM03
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
#ifdef Y700_TM03_PANEL_144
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
