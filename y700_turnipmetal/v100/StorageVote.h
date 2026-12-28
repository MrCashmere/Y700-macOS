// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "UfsReset.h"

namespace y700::storage {

// The only imported calibrated rate from the pinned OnePlus source is for
// HS Gear 5 rate B *two lanes*. Do not reuse it for an unknown FC link.
inline uint32_t knownPeak(const ufs_reset::Snapshot &link)
{
    using namespace ufs_reset;
    constexpr unsigned tx=7,rx=8,txLanes=9,rxLanes=10,series=13,pwr=kPwrModeAt;
    static_assert(kLocal[tx].id==0x1568 && kLocal[rx].id==0x1583 &&
                  kLocal[txLanes].id==0x1560 && kLocal[rxLanes].id==0x1580 &&
                  kLocal[series].id==0x156a && kLocal[pwr].id==0x1571);
    constexpr uint32_t needed=(1u<<tx)|(1u<<rx)|(1u<<txLanes)|(1u<<rxLanes)|(1u<<series)|(1u<<pwr);
    if (!link.taken || (link.localOk&needed)!=needed) return 0;
    const auto fast=[](uint32_t mode){return mode==1 || mode==4;};
    const auto mode=link.local[pwr];
    if (link.local[tx]!=5 || link.local[rx]!=5 || link.local[txLanes]!=2 ||
        link.local[rxLanes]!=2 || link.local[series]!=2 || !fast(mode>>4) || !fast(mode&15)) return 0;
    return 5836800u;
}

// Caller holds the existing CPU-QoS lock. No vote/boost is made for failed
// latency holds or an unobserved link. Release the same lease exactly once.
struct Lease {
    bool active=false;
    template<class Vote,class Boost>
    void begin(int handle,uint32_t peak,Vote vote,Boost boost) {
        if (active || handle<0 || !peak) return;
        vote(peak);boost(true);active=true;
    }
    template<class Vote,class Boost>
    void end(Vote vote,Boost boost) {
        if (!active) return;
        boost(false);vote(0);active=false;
    }
};

}
