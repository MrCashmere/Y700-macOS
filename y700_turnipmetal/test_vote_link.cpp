// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// The two sides share C names, not a type that carries the slot numbering.
// Compile them separately so a caller with the wrong header cannot move the
// model's observation point along with the vote.
#ifdef DISPLAY_CALLER
#include <cassert>
#include <mutex>
using IOLock = std::mutex;
static IOLock *IOLockAlloc() { return new IOLock; }
static void IOLockFree(IOLock *p) { delete p; }
static void IOLockLock(IOLock *p) { p->lock(); }
static void IOLockUnlock(IOLock *p) { p->unlock(); }
static void IOLog(const char *, ...) {}
#include "Bandwidth.inc"

void scanout() {
    assert(y700_bw_mode(3120, 165, true));
    assert(y700_bw_dp(2560, 1481, 240));
}
void releaseScanout() { delete y700bw::guard; }

#else
// Use the provider's real votes, fake RPMh bus and virtual clock.
// Origin: yzddmr6/onepluspad-2pro-macos, drivers/soc/gpu/tests/bandwidth-votes.cpp
#define main upstreamVotes
#include "bandwidth-votes.cpp"
#undef main

void scanout();
void releaseScanout();
void reportCpu(unsigned, uint32_t);

int main() {
    auto &votes = Sm8750Bandwidth();
    scanout();
    const auto panel = votes.needOf(SM8750_BANDWIDTH_DISPLAY);
    CHECK(panel.average == 9072508 && panel.peak == 2268127);
    reportCpu(0, 3072000);
    reportCpu(1, 3513600);
    const auto gold = votes.needOf(SM8750_BANDWIDTH_CPU0);
    const auto prime = votes.needOf(SM8750_BANDWIDTH_CPU1);
    CHECK(!gold.average && !prime.average && votes.needOf(SM8750_BANDWIDTH_DISPLAY) == panel);
    releaseScanout();
    if (failures) return 1;
    // A misplaced pair leaves the real CPU slots at their boot vote. Report
    // this exact mismatch separately from every other kind of test failure.
    if (gold.peak == 19044000 && prime.peak == 19044000) {
        if constexpr (SM8750_BANDWIDTH_USERS == 5) {
            CHECK(votes.needOf(1).peak == 14744000);
            CHECK(votes.needOf(2).peak == 16896000);
            if (failures) return 1;
        }
        std::puts("CPU votes did not reach either cluster");
        return 42;
    }
    CHECK(gold.peak == 14744000 && prime.peak == 16896000);
    CHECK(!votes.start(&io, &res));
    CHECK(votes.report().sent.average == panel.average && votes.report().sent.peak == prime.peak);
    for (uint32_t freq : {3072001u, 3532800u}) {
        reportCpu(0, freq);
        CHECK(votes.needOf(SM8750_BANDWIDTH_CPU0) == gold && votes.needOf(SM8750_BANDWIDTH_CPU1) == prime);
    }
    reportCpu(1, 3513601);
    CHECK(votes.needOf(SM8750_BANDWIDTH_CPU1).peak == 19044000);
    pass(7);
    CHECK(votes.report().sent.peak == prime.peak);
    pass(1);
    CHECK(votes.report().sent.peak == 19044000);
    reportCpu(1, 614400);
    pass(63);
    CHECK(votes.report().sent.peak == 19044000);
    pass(1);
    CHECK(votes.report().sent.peak == gold.peak);
    CHECK(!votes.park(true) && votes.report().sent.average == panel.average);
    CHECK(votes.report().sent.peak == std::max(uint32_t(Lowest), panel.peak));
    CHECK(!votes.unpark() && votes.report().sent.peak == gold.peak);
    for (auto call : calls) delete call;
    if (failures) return 1;
    std::puts("dual scanout and both clusters reached their slots");
}
#endif
