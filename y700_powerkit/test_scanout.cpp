// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "SleepScanout.h"
#include "refresh_table.h"
#include "ScanoutCycle.h"
#include <cassert>
#include <cstdio>
using namespace sm8750dpu::sleep_scanout;

struct Display {
    unsigned hz = 60, now = 0;
    unsigned en = 0;
    bool stuckRight = false, lost = false;
    uint32_t read(uint32_t off) const {
        if (lost && now >= 12000) return 0xffffffffu;
        const unsigned i = off/kIntfStride;
        switch (off%kIntfStride) {
        case kIntfTe: return (en>>i)&1;
        case kIntfStatus: return (en>>i)&1;
        case kIntfCountEn: return 1;
        case kIntfFrames: return (stuckRight && i) ? 0 : uint32_t(uint64_t(now)*hz/1000000);
        default: assert(false); return 0;
        }
    }
    Outcome resume() {
        State st{3,true,1};
        return start([this](uint32_t off){ return read(off); },
                     [this](uint32_t off, uint32_t value) {
                         assert(off%kIntfStride == kIntfTe && value == 1);
                         en |= 1u<<(off/kIntfStride);
                     },[this](uint32_t us){now+=us;},st);
    }
};

int main() {
    using sm8750dpu::y700::Cycle;
    for (unsigned mask=0;mask<4;mask++) {
        State stopped{mask,true,1};
        Cycle cycle;
        assert(cycle.cancel(3,stopped,true,3,false)==(mask!=3));
        assert(cycle.cancel(3,stopped,true,2,false));
        assert(cycle.cancel(3,stopped,false,3,false));
        assert(!cycle.cancel(2,stopped,false,0,false));
        cycle.pause(true);
        assert(cycle.paused());
        assert(cycle.finish(true,true,true,mask)==(mask==3));
        assert(cycle.rebuilds==(mask==3));
    }
    Cycle rollback, failed, retry, mmcx;
    rollback.undo(false);
    assert(!rollback.finish(true,false,true,3) && rollback.unsafe);
    assert(rollback.cancel(2,{},false,0,true));
    assert(!failed.finish(true,true,false,3) && !failed.rebuilds && failed.unsafe);
    assert(!mmcx.finish(false,false,false,0) && mmcx.unsafe);
    retry.undo(true);
    assert(retry.finish(true,false,true,3) && !retry.rebuilds);
    assert(!failed.finish(true,true,true,3));  // spurious second wake
    puts("PASS cold entry masks, rollback, duplicate wake, missing clocks and held flips");
    unsigned fails=0;
    for (auto m:y700refresh::kModes) {
        unsigned miss=0;
        for(unsigned phase=0;phase<1000000;phase+=1000) {
            Display d{m.hz,phase};
            if(!d.resume().ok) ++miss;
        }
        std::printf("%u Hz: %u/1000 false resume failures\n", m.hz,miss);
        fails+=miss;
    }
    Display frozen{120,0,0,true,false}, dead{120,0,0,false,true};
    assert(!frozen.resume().ok);
    const bool falseSuccess=dead.resume().ok;
    std::printf("unreadable status accepted as moving: %u\n", unsigned(falseSuccess));
    return (fails || falseSuccess) ? 1 : 0;
}
