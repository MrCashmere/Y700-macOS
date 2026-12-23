// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Run the real switch transaction on memory-backed registers.
#include <cassert>
#include <cstdio>
#define Y700_REFRESH_HOST_TEST
#include "dpu_refresh.cpp"

namespace {
uint32_t ctl[256], intf[2][256], dsi[2][256], power = 0x80000000;
int locks, elapsed;
enum Scenario { OK, STUCK, NO_EDGE, BAD_LINK } scenario;
extern "C" {
void IOLog(const char *, ...) {}
void IODelay(unsigned us) {
    elapsed += us;
    if (scenario == STUCK) return;
    if (ctl[kCtlFlush/4] == kCtlFlushIntfPeriph) {
        ctl[kCtlFlush/4] = 0;
        if (scenario == BAD_LINK) dsi[1][kDsiTotal/4] ^= 1;
    }
    if (scenario != NO_EDGE && elapsed >= 16700) ++intf[0][kIntfFrameCount/4];
}
void IOLockLock(void *) { assert(locks++ == 0); }
void IOLockUnlock(void *) { assert(--locks == 0); }
uint64_t mach_absolute_time() { return elapsed; }
void absolutetime_to_nanoseconds(uint64_t t, uint64_t *ns) { *ns = t * 1000; }
void *dpuFlipTransactionLock() { return &locks; }
bool osSymbolIsEqualTo(const void *, const char *) { return false; }
bool dpuVsyncFunction(const void *, void *, IOReturn *) { return false; }
void *ioDeviceMemoryWithRange(uint64_t, uint64_t) { assert(false); return nullptr; }
void *ioMemoryDescriptorMap(void *, uint32_t) { return nullptr; }
uintptr_t ioMemoryMapGetVirtualAddress(void *) { return 0; }
void osObjectRelease(void *) {}
}

void setup(Scenario s) {
    scenario=s;
    elapsed=0;
    ctl[kCtlFlush/4]=0;
    gRegs={(uintptr_t)&power,(uintptr_t)ctl,{(uintptr_t)intf[0],(uintptr_t)intf[1]},
           {(uintptr_t)dsi[0],(uintptr_t)dsi[1]},true,120};
    for (int i=0;i<2;++i) {
        intf[i][kIntfEn/4]=dsi[i][kDsiCtrl/4]=1;
        intf[i][kIntfLineCount/4]=121;
        intf[i][kIntfVsyncPeriod/4]=dsi[i][kDsiTotal/4]=0;
    }
}
void reject() {
    assert(applyRefreshHz(165)==kIOReturnNotReady && locks==0 && gRegs.currentHz==120);
    for (auto &link:dsi) assert(!link[kDsiTimingDbMode/4]);
}
}
int main() {
    setup(STUCK);
    ctl[kCtlFlush/4]=1;
    reject();
    assert(!dsi[0][kDsiTotal/4] && elapsed==25000);
    setup(OK);
    intf[0][kIntfLineCount/4]=2501;
    reject();
    assert(!dsi[0][kDsiTotal/4] && elapsed==20000);
    setup(STUCK); reject();
    setup(NO_EDGE); reject();
    setup(BAD_LINK); reject();
    // Only the first half matches. The next call must repair the second.
    scenario=OK;
    elapsed=0;
    assert(applyRefreshHz(165)==0 && locks==0 && elapsed>=16700);
    assert(dsi[0][kDsiTotal/4]==dsi[1][kDsiTotal/4]);
    for (const auto &m:y700refresh::kModes) {
        elapsed=0;
        assert(applyRefreshHz(m.hz)==0 && gRegs.currentHz==m.hz && !locks);
        elapsed=0;
        assert(applyRefreshHz(m.hz)==0 && elapsed==0 && !locks);
    }
    puts("PASS refresh switch: busy, scanout timeout, latch, frame, dual readback, four modes");
}
