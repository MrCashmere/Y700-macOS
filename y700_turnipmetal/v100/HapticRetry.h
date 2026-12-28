// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <stdint.h>
namespace y700retry {
// No timer or automatic pulse. An explicit caller asks again; a pair is
// admitted atomically. Time reversal, an early retry or a bad mask denies it.
struct Gate {
    uint64_t at[2]{};
    unsigned denied=0;
    bool may(unsigned mask,uint64_t now) const {
        if (!mask || (mask&~3u)) return false;
        for (unsigned i=0;i<2;i++) if(mask&denied&(1u<<i))
            if(now<at[i] || now-at[i]<500) return false;
        return true;
    }
    void finish(unsigned mask,unsigned good,bool ok,uint64_t now) {
        if (!mask || (mask&~3u)) return;
        unsigned failed=ok?0:((good&mask)==mask ? mask : mask&~good);
        denied=(denied&~mask)|failed;
        for(unsigned i=0;i<2;i++) if(failed&(1u<<i)) at[i]=now;
    }
};
}
