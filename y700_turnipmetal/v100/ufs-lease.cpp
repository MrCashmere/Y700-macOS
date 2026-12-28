// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "StorageVote.h"
#include <cassert>
#include <cstdio>
#include <vector>

int main(){
    using namespace y700::storage;
    ufs_reset::Snapshot s;
    s.taken=true;s.localOk=~0u;
    s.local[7]=s.local[8]=5;
    s.local[9]=s.local[10]=2;
    s.local[13]=2;s.local[ufs_reset::kPwrModeAt]=0x11;
    assert(knownPeak(s)==5836800);
    for(unsigned i:{7u,8u,9u,10u,13u,ufs_reset::kPwrModeAt}){
        auto missing=s;missing.localOk&=~(1u<<i);assert(!knownPeak(missing));
        auto other=s;other.local[i]=0;assert(!knownPeak(other));
    }
    s.local[ufs_reset::kPwrModeAt]=0x44;assert(knownPeak(s));
    s.local[ufs_reset::kPwrModeAt]=0x41;assert(knownPeak(s));
    s.local[ufs_reset::kPwrModeAt]=0x42;assert(!knownPeak(s));
    s.taken=false;assert(!knownPeak(s));
    Lease l;
    std::vector<int> trace;
    auto vote=[&](uint32_t peak){trace.push_back(peak ? 1 : 4); if(peak) assert(peak==5836800);};
    auto boost=[&](bool on){trace.push_back(on?2:3);};
    l.begin(-1,5836800,vote,boost);l.begin(0,0,vote,boost);l.end(vote,boost);
    assert(trace.empty());
    l.begin(1,5836800,vote,boost);l.begin(1,5836800,vote,boost);l.end(vote,boost);l.end(vote,boost);
    assert((trace==std::vector<int>{1,2,3,4}));
    puts("PASS FC UFS observed-link vote qualification and paired lease");
}
