// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Includes the exact 1.0 provider's host clock/RPMh bus and diagnostics.
#define main stock_bandwidth_tests
#include "bandwidth-votes.cpp"
#undef main
#include "../Bandwidth.h"
void board_finish();
void cpu_frequency(unsigned, unsigned);
int storage_take(int);
void storage_drop(int);
bool storage_boosted();
unsigned storage_peak();
void fc_snapshot(unsigned);int fc_take(int);void fc_drop(int);bool fc_boosted();int fc_released();
int main() {
    auto &v = Sm8750Bandwidth();
    constexpr auto panel = y700bw::scanout(1904, 3120, 165);
    constexpr auto ext = y700bw::scanout(2560, 1481, 240);
    constexpr auto peak = (panel + ext + 3) / 4;
    static_assert(peak > panel/4 && peak > ext/4);
    CHECK(y700_bw_mode(3120,165,true));
    CHECK(!v.start(&io,&res));
    v.need(SM8750_BANDWIDTH_CPU0,{0,Lowest});
    v.need(SM8750_BANDWIDTH_CPU1,{0,Lowest}); pass(Hold+1);
    cpu_frequency(0,3072000); cpu_frequency(1,3513600);
    CHECK(v.needOf(SM8750_BANDWIDTH_CPU0).peak>Lowest && v.needOf(SM8750_BANDWIDTH_CPU1).peak>Lowest);
    const auto gold=v.needOf(SM8750_BANDWIDTH_CPU0), prime=v.needOf(SM8750_BANDWIDTH_CPU1);
    CHECK(storage_take(-1)<0 && !storage_boosted() && !v.needOf(SM8750_BANDWIDTH_STORAGE).peak);
    CHECK(storage_take(0)==0 && storage_boosted() && v.needOf(SM8750_BANDWIDTH_STORAGE).peak==storage_peak());
    CHECK(y700_bw_dp(2560,1481,240)); pass(Hold+1);
    CHECK((v.needOf(SM8750_BANDWIDTH_DISPLAY)==Rate{panel,peak}));
    CHECK((v.needOf(SM8750_BANDWIDTH_EXTERNAL)==Rate{ext,peak}));
    CHECK((v.report().sent==Rate{panel+ext,std::max({peak,gold.peak,prime.peak,storage_peak()})}));
    CHECK(!v.park(true) && v.report().sent.average==panel+ext && !v.unpark());
    CHECK(y700_bw_sleep(true)); pass(Hold+1);
    CHECK(v.needOf(SM8750_BANDWIDTH_DISPLAY).average==0 && v.needOf(SM8750_BANDWIDTH_EXTERNAL).average==ext);
    CHECK(y700_bw_sleep(false)); pass(Hold+1);
    CHECK(y700_bw_mode(3120,60,true)); pass(Hold+1);
    auto before=v.needOf(SM8750_BANDWIDTH_DISPLAY);
    auto peer=v.needOf(SM8750_BANDWIDTH_EXTERNAL);
    refusal=49; CHECK(!y700_bw_mode(3120,165,false)); refusal=0;
    CHECK(v.needOf(SM8750_BANDWIDTH_DISPLAY)==before && v.needOf(SM8750_BANDWIDTH_EXTERNAL)==peer);
    CHECK((v.needOf(SM8750_BANDWIDTH_STORAGE)==Rate{0,storage_peak()}));
    CHECK(y700_bw_mode(3120,165,false)); y700_bw_abort_mode();
    CHECK(v.needOf(SM8750_BANDWIDTH_DISPLAY)==before);
    CHECK(!y700_bw_dp(3841,2160,60) && !y700_bw_dp(5120,2880,60) && v.needOf(SM8750_BANDWIDTH_EXTERNAL)==peer);
    CHECK(y700_bw_dp(0,0,0)); pass(Hold+1);
    CHECK(v.needOf(SM8750_BANDWIDTH_EXTERNAL).average==0 && v.needOf(SM8750_BANDWIDTH_DISPLAY).average==before.average);
    storage_drop(0);
    CHECK(!storage_boosted() && v.needOf(SM8750_BANDWIDTH_STORAGE)==Rate{});
    CHECK(v.needOf(SM8750_BANDWIDTH_CPU0)==gold && v.needOf(SM8750_BANDWIDTH_CPU1)==prime);
    // Independent FC generated caller. Counters and return values alone would
    // miss a wrong slot number; read all five slots of the real provider.
    const auto displayBefore=v.needOf(SM8750_BANDWIDTH_DISPLAY), externalBefore=v.needOf(SM8750_BANDWIDTH_EXTERNAL);
    for (unsigned gear : {4u,5u}) for (int handle : {-1,0,17}) {
        fc_snapshot(gear);
        CHECK(fc_take(handle)==handle);
        const bool votes=gear==5 && handle>=0;
        CHECK(fc_boosted()==votes);
        CHECK((v.needOf(SM8750_BANDWIDTH_STORAGE)==Rate{0,votes?5836800u:0u}));
        CHECK(v.needOf(SM8750_BANDWIDTH_DISPLAY)==displayBefore && v.needOf(SM8750_BANDWIDTH_EXTERNAL)==externalBefore);
        CHECK(v.needOf(SM8750_BANDWIDTH_CPU0)==gold && v.needOf(SM8750_BANDWIDTH_CPU1)==prime);
        if(handle>=0){fc_drop(handle);CHECK(fc_released()==handle);}
        CHECK(!fc_boosted() && v.needOf(SM8750_BANDWIDTH_STORAGE)==Rate{});
    }
    board_finish();
    for(auto call:calls) delete call;
    if(failures) return 1;
    puts("PASS FC scanouts on the real five-slot provider: join, park, sleep, failed settle, undo, removal, actual thermal/UFS hold-release call sites");
}
