// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "HapticRetry.h"
#include <cassert>
#include <cstdio>
int main() {
    for(unsigned healthy=1;healthy<=2;healthy++) {
        const unsigned bad=3^healthy;
        y700retry::Gate g;
        assert(!g.may(0,0) && !g.may(4,0) && g.may(3,0));
        g.finish(3,healthy,false,1000);
        assert(g.may(healthy,1000) && !g.may(bad,999) && !g.may(3,1499));
        g.finish(healthy,healthy,true,1499);
        assert(!g.may(bad,1499) && g.may(bad,1500) && g.may(3,1500));
        g.finish(bad,0,false,1500);
        assert(!g.may(3,1999) && g.may(3,2000));
        g.finish(3,3,true,2000); assert(!g.denied);
        g.finish(3,3,false,2000); assert(!g.may(healthy,2499)); // failure with no attributable side
        g.finish(3,0,false,UINT64_MAX-20); assert(!g.may(3,9) && !g.may(3,UINT64_MAX));
    }
    puts("PASS FC haptic one-sided explicit retry eligibility: 499/500ms, peer independence, double failure, time reversal; no waveform/device");
}
