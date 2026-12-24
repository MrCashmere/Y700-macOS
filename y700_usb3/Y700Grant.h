// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "Y700Route.h"
#include "ControllerLoan.h"

namespace y700 {
// Evidence supplied by the existing power/controller owner while it holds
// its locks. A grant transfers *use*, not permission to vote rails down.
struct Resources {
    bool controllerReleased=false, l2d=false, l3g=false, domain=false;
    bool dpIdle=false, routeLocked=false, awakeHeld=false;
};

// One per physical combo PHY. The producer serializes offer/withdraw with
// route changes, and must keep its resources until the grant is free.
// A competing DP or port request withdraws permission to start new work
// immediately but cannot take hardware from an in-flight restoration.
class Grant {
    enum : uint64_t { offered=1, taken=2, retiring=3, phase=3 };
    alignas(8) uint64_t word=0;
    uint64_t load() const { return __atomic_load_n(&word,__ATOMIC_ACQUIRE); }
    bool replace(uint64_t old,uint64_t next) {
        return __atomic_compare_exchange_n(&word,&old,next,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    }
    static uint64_t key(const Session &s) {
        return (s.generation<<4) | (uint64_t(s.cc-1)<<3) | (uint64_t(s.dsp)<<2);
    }
public:
    Grant()=default;
    Grant(const Grant&)=delete;
    Grant& operator=(const Grant&)=delete;
    bool free() const { return load()==0; }
    bool offer(const ControllerLoan &loan,const Resources &r,const Route &route,
               uint64_t now,unsigned selected,unsigned mapped,unsigned cc) {
        Session s{};
        if (loan.phase!=LoanPhase::starting || !loan.latched || loan.diagnostic ||
            !r.controllerReleased || !r.l2d || !r.l3g || !r.domain || !r.dpIdle ||
            !r.routeLocked || !r.awakeHeld || !route.session(s,now,selected,true,true,cc) ||
            s.sharedPin || !matches(s,route.witnesses.pan,mapped,route.epoch) || s.generation>>60) return false;
        return replace(0,key(s)|offered);
    }
    bool tryPin(const Session &s) {
        return !s.sharedPin && eligible(s) && s.dsp<2 && !(s.generation>>60) && replace(key(s)|offered,key(s)|taken);
    }
    bool pinned() const { return (load()&phase)>=taken; }
    bool current(const Session &s) const {
        return !s.sharedPin && eligible(s) && s.dsp<2 && !(s.generation>>60) && load()==(key(s)|taken);
    }
    bool withdraw() {
        for (;;) {
            auto v=load();
            if (!v || (v&phase)==retiring) return !v;
            if ((v&phase)==offered) { if (replace(v,0)) return true; }
            else if (replace(v,(v&~phase)|retiring)) return false;
        }
    }
    // Only the successful claimant may call unpin, after all restoration.
    bool unpin() {
        auto v=load();
        if ((v&phase)<taken) return false;
        return replace(v,0) || replace((v&~phase)|retiring,0);
    }
};
} // namespace y700
