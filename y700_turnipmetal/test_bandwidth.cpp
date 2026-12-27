// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include <cassert>
#include <cstdio>
#include <mutex>
#include <thread>
#include <vector>
#include "Bandwidth.h"
#include "Sm8750Bandwidth.h"
using IOLock = std::mutex;
static IOLock *IOLockAlloc() { return new IOLock; }
static void IOLockFree(IOLock *p) { delete p; }
static void IOLockLock(IOLock *p) { p->lock(); }
static void IOLockUnlock(IOLock *p) { p->unlock(); }
static void IOLog(const char *, ...) {}
static int result;
static unsigned settles;
static y700bw::Vote last;
// Both scanouts share slot 0. The five-client header keeps that ID but shifts the CPU votes.
static_assert(SM8750_BANDWIDTH_DISPLAY == 0 && SM8750_BANDWIDTH_USERS == 3,
              "TM03 display requires the v0.15 bandwidth ABI");
extern "C" void sm8750_bandwidth(unsigned user, uint32_t average, uint32_t peak) {
    assert(user == SM8750_BANDWIDTH_DISPLAY);
    assert((!average && !peak) || (peak >= 800000 && uint64_t(peak)*4 >= average));
    last = {average, peak};
}
extern "C" int sm8750_bandwidth_settle() { ++settles; return result; }
#include "Bandwidth.inc"
int main() {
    using namespace y700bw;
    std::thread panel([]{ for(int i=0;i<2000;++i) y700_bw_mode(3400,120,true); });
    std::thread dp([]{ for(int i=0;i<2000;++i) assert(y700_bw_dp(3840,2250,60)); });
    panel.join(); dp.join();
    assert(last.average == 3728794u + 2488320u && settles==2000);
    const unsigned uhd = last.average;
    y700_bw_sleep(true);
    assert(last.average==2488320);
    y700_bw_sleep(false);
    assert(last.average==uhd);
    y700_bw_mode(3120,165,false);
    assert(last.average==maximum+2488320);
    y700_bw_mode(3120,90,false); // prior mode not confirmed
    assert(last.average==maximum+2488320);
    y700_bw_mode(3120,90,true);
    assert(last.average==scanout(1904,3120,90)+2488320);
    assert(y700_bw_dp(2560,1481,240));
    assert(last.average==scanout(1904,3120,90)+scanout(2560,1481,240));
    result = -1;
    const auto before = last;
    assert(!y700_bw_mode(3120,165,false));
    assert(last.average==before.average && last.peak==before.peak);
    assert(!y700_bw_dp(1920,1125,60));
    assert(last.average==before.average && last.peak==before.peak);
    result = 0;
    assert(y700_bw_mode(3120,165,false)); // Timing written, hardware has not confirmed.
    result = -1;
    assert(!y700_bw_mode(6800,60,false));
    assert(last.average==maximum+scanout(2560,1481,240));
    assert(y700_bw_dp(0,0,0));
    result = 0;
    y700_bw_mode(6800,60,true);
    assert(last.average==scanout(1904,3400,120));
    assert(!y700_bw_dp(99999,10000,10000));
    y700_bw_sleep(true);
    assert(!last.average && !last.peak);
    result = -1;
    assert(!y700_bw_sleep(false));
    assert(last.average==scanout(1904,3400,120));
    result = 0;
    assert(y700_bw_sleep(false));
    delete guard;
    puts("PASS TM03 serialized bandwidth, 4000 updates, uncertain latch, QHD240/UHD60, RPMh failure and sleep");
}
