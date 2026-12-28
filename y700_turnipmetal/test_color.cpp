// SPDX-License-Identifier: BSD-2-Clause-Patent
// The TM03 colour worker over the local register model. No display or IORegistry access.
#include "DpuSliceArgs.h"
#include "DpuNightShift.h"
#include "dpu_model.h"
#include <cassert>
#include <cstring>
#include <string>

using namespace sm8750dpu;
using namespace sm8750dpu::slices;
struct Registers : model::Dpu {
    bool loseRead = false;
    uint32_t rd(uint64_t address) {
        const auto value = model::Dpu::rd(address);
        if (loseRead && address == pccReg(1, 0x1c)) {
            loseRead = false;
            return value ^ 1;
        }
        return value;
    }
} gIo;
struct Service {
    std::string words;
    void setProperty(const char *name, const char *value) {
        assert(!std::strcmp(name, "sm8750-dpu-night-shift-pcc"));
        words = value;
    }
} service, *gService = &service;
static SliceArgs gA;
static struct {
    pcc::NightShift nightShift;
    unsigned panelCalls = 0;
    bool wake = false;
    int panelWant = -1;
} gS;
static pcc::PanelPcc gNightShiftBase, gNightShiftLast;
static unsigned gPccApplies, gPccFailures, logs;
static bool gLock, gPccBroken, gDisplayOff, gAsleep, gPanelUnsafe;
static void IOLockLock(bool &lock) { assert(!lock); lock = true; }
static void IOLockUnlock(bool &lock) { assert(lock); lock = false; }
static void note(const char *, ...) { ++logs; }
#include "NightShiftWorker.inc"

static void IOLockWakeup(bool &lock, void *state, bool) { assert(lock && state == &gS); }
static void updateSleepFlags() {}
static void nightShiftUpdate(bool replay, const char *why) { nightShiftUpdateLocked(replay, why); }
struct Symbol { bool isEqualTo(const char *n) const { return !std::strcmp(n, "Sm8750DpuPanel"); } };
static bool notify(bool on) {
    Symbol event;
    const auto *name = &event;
    constexpr int kIOReturnSuccess = 0;
    int rc = -1, *result = &rc;
    void *p1 = on ? &event : nullptr;
#include "ColorNotify.inc"
    return false;
}
static void power(bool on) {
    assert(notify(on) && gS.wake && gS.panelWant == int(on) && !gLock);
    const int want = gS.panelWant;
    gS.wake = false;
    gS.panelWant = -1;
    const bool modeSet = false, nightShiftDirty = false, panelOk = true;
#include "ColorWake.inc"
    assert(gDisplayOff != on && !gLock);
}

#ifndef Y700_COLOR_WORKER_FIXTURE_ONLY
int main() {
    using namespace pcc;
    assert(!notify(true) && !gS.wake);
    gA = readStartupArgs([](const char *name, uint32_t *v, size_t) {
        if (std::strcmp(name, "native-gop-display-night-shift")) return false;
        *v = 1;
        return true;
    }, [](const char *, char *, size_t){ return false; });
    assert(gA.nightShift && !gA.panel && !gA.pcc);
    const uint64_t one = 1ull << 32;
    const uint64_t unity[9] = {one,0,0,0,one,0,0,0,one};
    const uint64_t blank[9] = {};
    uint64_t warm[9] = {one,one/8,0,0-one/4,3*one/4,0,0,0,one/2};
    auto &state = gS.nightShift;
    auto apply = [](bool replay = false) { nightShiftUpdateLocked(replay, "host"); };
    gIo.pccShadow[0][4] = gIo.pccActive[0][4] = 0x1234;
    gIo.pccShadow[1][4] = gIo.pccActive[1][4] = 0x5678;
    assert(capturePanelPcc(gIo, readPath(gIo), gNightShiftBase));
    gNightShiftLast = gNightShiftBase;
    assert(state.setMatrix(warm) == NightShift::Input::accepted && !state.neutral());
    apply();
    assert(gPccApplies == 1 && !gPccFailures && logs == 1 && !gLock);
    for (unsigned d : {0u, 1u}) {
        const auto *p = gIo.pccActive[d];
        assert(p[0] == 1 && p[4] == 0x8000 && p[5] == 0x3e000 && p[7] == 0x1000);
        assert(p[8] == 0x6000 && p[12] == 0x4000);
    }
    const auto first = service.words;
    assert(first.find("08000 3e000 00000") != std::string::npos);
    for (unsigned i = 1; i <= 32; ++i) {
        warm[8] = one/2 + i * (one/128);
        assert(state.setMatrix(warm) == NightShift::Input::accepted);
        apply();
        for (unsigned d : {0u, 1u}) assert(gIo.pccActive[d][12] == 0x4000 + 256*i);
    }
    assert(logs == 1 && gPccApplies == 33 && service.words != first);
    const auto prior = gNightShiftLast;
    assert(state.setMatrix(blank) == NightShift::Input::blank);
    warm[8] = 5*one;
    assert(state.setMatrix(warm) == NightShift::Input::invalid);
    apply();
    assert(same(prior, gNightShiftLast) && gPccApplies == 33);
    state.setCorrection(kOne/2);
    gIo.loseRead = true;
    apply();
    assert(gPccFailures == 1 && !gPccBroken && same(prior, gNightShiftLast));
    power(false);
    apply(true);
    assert(gPccApplies == 34);
    power(true);
    assert(gS.panelCalls == 2 && gPccApplies == 35);
    for (unsigned d : {0u, 1u}) assert(gIo.pccActive[d][12] == 0x3000);
    assert(state.setMatrix(unity) == NightShift::Input::accepted && state.neutral());
    apply();
    assert(same(gNightShiftLast, gNightShiftBase));
    assert(gIo.pccActive[0][4] == 0x1234 && gIo.pccActive[1][4] == 0x5678);
    assert(gIo.refused.empty() && !gIo.storesTo(pccReg(2,0)) && !gIo.storesTo(pccReg(3,0)));
    // The two halves may have different factory PCC gains. Compose the scalar even before the first callback.
    NightShift pending;
    pending.setCorrection(kOne/2);
    warm[8] = one/2;
    assert(pending.setMatrix(warm) == NightShift::Input::accepted);
    gNightShiftBase.dspp[1] = {pccWords(diagonal(kOne/2,kOne,kOne), true), true};
    auto composed = nightShiftPrograms(gNightShiftBase, pending);
    assert(composed.dspp[0].words.w[0][0] == 0x4000 && composed.dspp[1].words.w[0][0] == 0x2000);
    assert(composed.dspp[1].words.w[0][1] == 0x0400);
    std::puts("PASS TM03 location 9, first warm matrix, 32 step ramp, correction, both DSPPs, refusal and exact restore");
}
#endif
