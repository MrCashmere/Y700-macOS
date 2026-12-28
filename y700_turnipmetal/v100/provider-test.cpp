// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Includes the exact 1.0 provider's host clock/RPMh bus and diagnostics.
#define main stock_bandwidth_tests
#include "bandwidth-votes.cpp"
#undef main
#include "../Bandwidth.h"
void board_finish();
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
    v.need(SM8750_BANDWIDTH_STORAGE,{77,Lowest});
    CHECK(y700_bw_dp(2560,1481,240)); pass(Hold+1);
    CHECK((v.needOf(SM8750_BANDWIDTH_DISPLAY)==Rate{panel,peak}));
    CHECK((v.needOf(SM8750_BANDWIDTH_EXTERNAL)==Rate{ext,peak}));
    CHECK((v.report().sent==Rate{panel+ext+77,std::max(peak,uint32_t(Lowest))}));
    CHECK(!v.park(true) && v.report().sent.average==panel+ext && !v.unpark());
    CHECK(y700_bw_sleep(true)); pass(Hold+1);
    CHECK(v.needOf(SM8750_BANDWIDTH_DISPLAY).average==0 && v.needOf(SM8750_BANDWIDTH_EXTERNAL).average==ext);
    CHECK(y700_bw_sleep(false)); pass(Hold+1);
    CHECK(y700_bw_mode(3120,60,true)); pass(Hold+1);
    auto before=v.needOf(SM8750_BANDWIDTH_DISPLAY);
    auto peer=v.needOf(SM8750_BANDWIDTH_EXTERNAL);
    refusal=49; CHECK(!y700_bw_mode(3120,165,false)); refusal=0;
    CHECK(v.needOf(SM8750_BANDWIDTH_DISPLAY)==before && v.needOf(SM8750_BANDWIDTH_EXTERNAL)==peer);
    CHECK((v.needOf(SM8750_BANDWIDTH_STORAGE)==Rate{77,Lowest}));
    CHECK(y700_bw_mode(3120,165,false)); y700_bw_abort_mode();
    CHECK(v.needOf(SM8750_BANDWIDTH_DISPLAY)==before);
    CHECK(!y700_bw_dp(4000,1481,240) && v.needOf(SM8750_BANDWIDTH_EXTERNAL)==peer);
    CHECK(y700_bw_dp(0,0,0)); pass(Hold+1);
    CHECK(v.needOf(SM8750_BANDWIDTH_EXTERNAL).average==0 && v.needOf(SM8750_BANDWIDTH_DISPLAY).average==before.average);
    board_finish();
    for(auto call:calls) delete call;
    if(failures) return 1;
    puts("PASS FC scanouts on the real five-slot provider: join, park, sleep, failed settle, undo, removal, independent storage");
}
