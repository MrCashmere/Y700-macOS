// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "HostLoan.h"
#include "../y700_usb3/coexist/Cable.h"
#include "UsbHandoff.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>

namespace {
using namespace sm8750usbhost;
using namespace sm8750usb;
using erhaipower::UsbcPresence;
namespace trace { enum { kRelease, kReleased }; }

// Only time, register reads, platform calls and logs are simulated. The two
// generated includes are the actual loan decisions before and after R3.
struct Manager {
    bool legacy=false, dwc3Owns=true, domain=true, up=true, stop=true, reclaim=true;
    bool gReturnSafe=true;
    unsigned domains=0, releases=0, reclaims=0, cancels=0;
    unsigned gLoanRequest=0;
    uint64_t now=1000, gLoanRequestAt=0;
    uint32_t presence=0, releaseStatus=kHoReleased;
    const char *gLoanFailure=nullptr, *gLoanEndReason=nullptr;
    void *self=nullptr;
    ControllerLoan gLoan{};
    RoleSwitch rs{};
    PortSession session{};
    PortWitnesses w{};
    struct { unsigned diagnosticSeconds=3, handoff=6; } gArgs;
    struct Mixed {
        bool revoked=false;
        bool drain(bool) {return revoked;}
    } dock;
    Mixed *mixed=&dock;
    struct Caps { unsigned maxPorts=1; };
    struct Live { bool active=false; Caps x{}; } gLive;
    struct { bool ccs=true; unsigned rd(unsigned) { return ccs ? kPortCcs : 0; } } gHal;
    struct { void end() {} } gTrace;
    Manager() { rs.enabled=true; }
    unsigned portscAt(const Caps &, unsigned i) { return i; }
    unsigned bootArg(const char *,unsigned) { return 0; }
    uint64_t nowMs() const { return now; }
    void note(const char *,...) {}
    void traceBegin(int,bool) {}
    void traceStep(unsigned) {}
    void publishLoan(void *,const char *) {}
    void loanFailure(const char *reason) { gLoanFailure=reason; }
    bool sharedDomain(bool) { ++domains; return domain; }
    uint32_t dwc3Ask(unsigned ask,unsigned) {
        if (ask==kAskRelease) { ++releases; return releaseStatus; }
        if (ask==kAskCancel) { ++cancels; return kHoDevice; }
        assert(ask==kAskReclaim);
        ++reclaims;
        return reclaim ? kHoDevice : kHoFailed;
    }
    bool liveUp(Live &l) {
        assert(gLoan.phase==LoanPhase::starting);
        if (up) { gLoan.started(); l.active=true; }
        return up;
    }
    bool liveDown(Live &l) { l.active=false; return stop; }
    void pass(Role role,bool ready=true) {
        const bool published=true;
        w.ucsiReady=w.ucsi.valid=ready;
        w.ucsi.connected=role!=Role::none;
        w.ucsi.partnerType=role==Role::host ? sm8750ucsi::kPartnerUfp : sm8750ucsi::kPartnerDfp;
        w.ucsi.partnerFlags=sm8750ucsi::kPartnerFlagUsb;
        const auto v=portView(w);
        if (ready) presence=UsbcPresence::next(presence,true,w.ucsi.connected);
        if (legacy) {
#include "r2.inc"
        } else {
#include "r3.inc"
        }
    }
    void requestHost() {
        pass(Role::host);
        assert(!gLive.active);
        now+=rs.debounceMs;
        pass(Role::host);
    }
    void host() {
        requestHost();
        assert(gLive.active && gLoan.phase==LoanPhase::host && gLoan.latched);
        assert(rs.current==Role::host && !rs.deadline());
    }
    void unplug() {
        pass(Role::none);
        assert(!gLive.active && !rs.deadline() && rs.current==Role::device);
    }
};

void refused() {
    for(bool legacy:{true,false}) for(bool held:{true,false}) {
        Manager m;
        m.legacy=legacy;
        m.gLoan.phase=held ? LoanPhase::held : LoanPhase::device;
        m.gLoan.latched=true;
        m.requestHost();
        unsigned wakes=0;
        // Simulate an already-expired portWait deadline. Bound the R2 loop.
        while(m.rs.deadline() && m.rs.deadline()<=m.now && wakes<1024) {
            ++wakes;
            m.pass(Role::host);
        }
        assert(!m.releases && !m.reclaims && m.gLoan.latched);
        if (legacy) {
            assert(wakes==1024 && m.domains==1025 && m.rs.deadline()==m.now);
        } else {
            assert(!wakes && !m.domains && !m.rs.deadline() && m.rs.failures==1);
            for(unsigned i=0;i<20;++i) m.pass(Role::host);
            assert(!m.domains && m.rs.failures==1);
            m.unplug();
            if (held) {
                m.requestHost();
                assert(m.gLoan.phase==LoanPhase::held && !m.domains && !m.rs.deadline());
            } else m.host();
        }
    }
    for(auto phase:{LoanPhase::idle,LoanPhase::starting,LoanPhase::host,LoanPhase::returning,
                    LoanPhase::device,LoanPhase::held}) {
        for(bool latch:{true,false}) {
            ControllerLoan l;
            l.phase=phase; l.latched=latch;
            const bool allowed=y700LoanAvailable(l);
            assert(allowed==l.begin(1000,0,false));
        }
    }
    std::puts("PASS R2 refused loan: 1024 immediate wakes; R3: one refusal, zero wake deadline/domain reads");
}

void transitions() {
    Manager m;
    m.host();
    m.pass(Role::none,false); // stale data alone never ends ownership
    assert(m.gLive.active && !m.reclaims);
    m.pass(Role::device);
    assert(!m.gLive.active && !m.rs.failedThisConnection && y700LoanAvailable(m.gLoan));
    m.host(); // confirmed role swap with no cable removal
    assert(m.rs.toHost==2 && m.rs.toDevice==1);
    // A detach and replug arrive in one snapshot. Give the next plug its own debounce.
    m.presence=UsbcPresence::next(m.presence,true,false);
    m.pass(Role::host);
    assert(!m.gLive.active && m.rs.deadline()==m.now+1000);
    m.now+=999; m.pass(Role::host); assert(!m.gLive.active);
    ++m.now; m.pass(Role::host); assert(m.gLive.active);
    m.unplug();
    for(unsigned i=0;i<100;++i) {
        m.host();
        m.unplug();
        assert(!m.gLoan.latched && !m.rs.failedThisConnection);
    }
    assert(m.releases==103 && m.reclaims==103 && !m.rs.failures);
    std::puts("PASS role swap, stale status, missed detach, 100 repeated plug/unplug cycles");
}

void failures() {
    Manager m;
    m.domain=false; m.requestHost();
    assert(!m.releases && m.rs.deadline()==m.now+2000);
    m.domain=true; m.now+=2000; m.pass(Role::host);
    assert(m.gLive.active && !m.rs.deferred);
    m.unplug();
    for(bool stop:{true,false}) {
        Manager f;
        f.host();
        f.stop=stop; f.reclaim=false;
        f.pass(Role::device);
        assert(f.gLoan.phase==LoanPhase::held && f.gLoan.latched && f.rs.failedThisConnection);
        unsigned queries=f.domains;
        f.unplug(); f.requestHost();
        assert(f.releases==1 && f.domains==queries && !f.rs.deadline());
    }
    for(auto status:{kHoDevice,kHoReleasing,kHoUnsafe,kHoReleased}) {
        Manager f;
        f.up=false; f.releaseStatus=status;
        f.requestHost();
        assert(!f.gLive.active && !f.rs.deadline() && f.gLoan.latched && f.rs.failures==1);
        assert(f.cancels==(status==kHoDevice || status==kHoReleasing));
        f.now+=3000; f.pass(Role::host);
        assert(f.releases==1);
        f.unplug(); f.releaseStatus=kHoReleased; f.up=true; f.host();
    }
    std::puts("PASS domain defer, release cancellation, unsafe halt, startup failure and held return");
}

void diagnostic() {
    for(unsigned budget:{0u,3601u}) {
        Manager m;
        m.gArgs.diagnosticSeconds=budget;
        m.gLoanRequest=1;
        m.pass(Role::device);
        assert(!m.releases && m.gLoanRequest==2 && !m.rs.deadline() && !m.gLoan.latched);
    }
    for(bool timeout:{true,false}) {
        Manager m;
        m.gLoanRequest=1;
        m.pass(Role::device);
        assert(m.gLoan.diagnostic && m.gLoan.deadline==4000 && m.gLive.active);
        m.now=3999; m.pass(Role::device);
        assert(m.gLive.active && m.gLoan.sawDevice);
        if(timeout) ++m.now;
        else m.gHal.ccs=false;
        m.pass(Role::device);
        assert(!m.gLive.active && !m.gLoan.deadline && !m.rs.deadline() && m.gLoan.latched);
        assert(m.rs.failedThisConnection==timeout);
        m.requestHost();
        assert(!m.rs.deadline() && m.releases==1);
        m.unplug(); m.host();
        assert(!m.gLoan.diagnostic && m.releases==2);
    }
    // The diagnostic exception must never be cleared as a normal role swap.
    for(LoanEnd reason:{LoanEnd::role,LoanEnd::timeout,LoanEnd::failure}) {
        Manager m;
        assert(m.gLoan.begin(m.now,2000,true));
        m.gLoan.started(); assert(m.gLoan.returning());
        y700Returned(m.gLoan,m.rs,reason,true,true);
        assert(m.gLoan.latched && m.rs.failedThisConnection && !m.gLoan.deadline);
    }
    std::puts("PASS diagnostic invalid budgets, timeout, observed disconnect, latch until detach");
}
}
int main() {
    refused(); transitions(); failures(); diagnostic();
    y700dock::Cable cable;
    assert(!cable.offer(3,1) && !cable.offer(4,0));
    for (unsigned pin : {4u,6u}) for (unsigned cc : {1u,2u}) {
        const auto old=cable.offer(pin,cc);
        assert(old && !cable.offer(pin,cc) && cable.available()==old);
        assert(cable.pin(old) && !cable.pin(old));
        cable.revoke();
        assert(!cable.retire() && !cable.available() && !cable.pin(old));
        assert(cable.unpin(old) && cable.retire());
        const auto next=cable.offer(pin,cc);
        assert(next!=old && !cable.pin(old) && cable.pin(next));
        assert(!cable.unpin(old) && cable.unpin(next) && cable.retire());
    }
    for (bool safe : {false,true}) {
        Manager m;
        m.host();
        m.stop=safe;
        m.dock.revoked=true;
        m.pass(Role::host);
        assert(!m.gLive.active && m.reclaims==unsigned(safe));
        m.dock.revoked=false;
        m.pass(Role::host);
        assert(m.gLive.active==safe && m.releases==(safe?2u:1u));
    }
    std::puts("PASS D/F cable revocation, stale loan replay, stopped and held host returns");
}
