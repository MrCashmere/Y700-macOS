// SPDX-License-Identifier: BSD-2-Clause-Patent
// Serialized SS host path. Standalone remains USB-only. A dock has a
// separate owner with a shared COM lease and private USB PCS lifetime.
// No callbacks registered, no USB2 fallback, DP, routing or DMA operations.
#pragma once
#include "Y700Clocks.h"
#include "Y700Grant.h"
#include "Y700Link.h"

namespace y700 {
enum class Progress : uint8_t { idle, training, gen1, gen2, drain, blocked };

template<class Owner> class Gen2 {
    ClockBus<Owner> bus;
    HostSession<ClockBus<Owner>> host;
    LinkWatch link{};
    Session cable{};
    uint32_t caps[8]={};
    bool haveCaps=false;
    uint64_t since=0, lastPoll=0;
    bool counting=false;
    Progress state=Progress::idle;

    bool stillAttached(const Route &route,uint64_t now,unsigned selected,unsigned gpioCC) {
        // halted in Session records the pre-switch handoff, not current xHCI state.
        Session current{};
        return route.session(current,now,selected,cable.halted,true,gpioCC) &&
               current.generation==cable.generation && current.cc==cable.cc &&
               current.sharedPin==cable.sharedPin &&
               matches(current,route.witnesses.pan,pan,route.epoch) &&
               route.witnesses.pan.port==pan && bus.current(cable);
    }
    unsigned pan=~0u;

    bool readCaps(Xhci &x) {
        if (!bus.powered() || prtcap(bus.rd(hw::kDwc3+kGctl))!=kPrtcapHost) return false;
        for (unsigned i=0;i<8;i++) {
            x.cap[i]=bus.rd(kXhci+4*i);
            // A cached protocol range may only serve this controller.
            if (haveCaps && x.cap[i]!=caps[i]) return false;
        }
        decodeCaps(x);
        if (!x.sane) return false;
        for (unsigned i=0;i<8;i++) caps[i]=x.cap[i];
        haveCaps=true;
        return true;
    }
    Progress drain() {
        link={};
        return state=Progress::drain;
    }

public:
    explicit Gen2(Owner &owner):bus(owner),host(bus) {}
    const SwitchResult &switchResult() const {return host.sw;}
    Progress progress() const { return state; }
    uint32_t lastPortStatus() const { return link.portsc; }

    // Precondition: the existing owner has released the device controller
    // and supplied the *verified* DSP port index and independent CC sample.
    // idle means no remaining claim. blocked requires a finish() retry.
    Progress start(const Route &route,uint64_t now,unsigned selected,unsigned mapped,
                   unsigned gpioCC,bool exclusive,const HostPolicy &policy) {
        if (state!=Progress::idle) return state;
        if (!exclusive || !policy.utmiAsPipe || mapped>1 ||
            !route.session(cable,now,selected,true,exclusive,gpioCC) ||
            !matches(cable,route.witnesses.pan,mapped,route.epoch)) return state;
        if (!bus.reserve(cable)) return state;
        pan=mapped;
        link={};
        haveCaps=false;
        counting=false;
        lastPoll=now;
        if (!host.enter(route,now,selected,mapped,gpioCC,exclusive,policy,true)) {
            // A controller that was already running may fail the preflight
            // before WarmPhy ever takes responsibility for the reservation.
            if (!host.safe || (bus.held && !bus.unpin())) return state=Progress::blocked;
            return state;
        }
        if (!bus.current(cable) || !host.phy.pipeRunning() ||
            (host.phy.general()&(selectMask|disable))) return drain();
        return state=Progress::training;
    }

    // Call after the host stack has started xHCI. Losing the cable, port
    // lease, valid clock or training deadline requests an orderly stop.
    // Never reset a port, write PORTSC, or switch roles from this sampler.
    Progress poll(const Route &route,uint64_t now,unsigned selected,unsigned gpioCC) {
        if (!host.live || state==Progress::blocked || state==Progress::drain) return state;
        if (now<lastPoll || (counting && now-since>=2000) ||
            !stillAttached(route,now,selected,gpioCC) ||
            !host.phy.pipeRunning() || (host.phy.general()&(selectMask|disable))) return drain();
        lastPoll=now;
        Xhci x{};
        if (!readCaps(x)) return drain();
        if (cable.sharedPin && (bus.rd(kXhci+x.capLength+kOpUsbSts)&(kUsbStsHse|kUsbStsHce)))
            return drain();
        if (!link.table.port) {
            if (!link.table.discover(bus,x)) return drain();
            link.epoch=cable.generation;
            link.cc=cable.cc;
        }
        x.walked=true; // bounded protocol walk above, no reads of unrelated ports
        const Rate rate=link.poll(host,x,cable,now);
        if (!bus.current(cable) || !host.phy.pipeRunning() ||
            (host.phy.general()&(selectMask|disable))) return drain();
        if (rate!=Rate::unknown) {
            counting=false;
            return state=rate==Rate::gen2 ? Progress::gen2 : Progress::gen1;
        }
        // Keep the host available for downstream hotplug. A running xHCI
        // without an SS device is normal for a dock. Faults still time out.
        if (cable.sharedPin && link.table.port && link.portsc!=~0u &&
            !(link.portsc&(kPortCcs|kPortOca|kPortCec))) counting=false;
        else if (!counting) { since=now; counting=true; }
        return state=Progress::training;
    }

    // Stop must be confirmed both by the owner (DMA/interrupt teardown)
    // and by xHCI. A partial restore keeps the grant for a later retry.
    bool finish(bool ownerStopped) {
        if (state==Progress::idle) return true;
        state=Progress::blocked;
        if (!ownerStopped || (bus.held && !bus.pinned())) return false;
        if (host.live) {
            Xhci x{};
            if (!readCaps(x)) return false;
            auto op=kXhci+x.capLength;
            if ((bus.rd(op+kOpUsbCmd)&(kUsbCmdRun|kUsbCmdHcrst)) ||
                (bus.rd(op+kOpUsbSts)&(kUsbStsHalted|kUsbStsCnr|kUsbStsHce|kUsbStsHse))!=kUsbStsHalted)
                return false;
        }
        if (!host.leave() || (bus.held && !bus.unpin()) || bus.used) return false;
        link={};
        cable={};
        state=Progress::idle;
        return true;
    }
};

// One persistent instance per combo PHY. The platform supplies its existing
// KernelHal by reference. Only withdraw() may race the serialized worker.
template<class Hal> class Standalone {
    struct Owner : Grant {
        Hal &hal;
        explicit Owner(Hal &h):hal(h) {}
        uint32_t rd(uint64_t pa) { return hal.rd(pa); }
        void wr(uint64_t pa,uint32_t v) { hal.wr(pa,v); }
        bool glueClocked() { return hal.glueClocked(); }
        void delayUs(unsigned us) { hal.delayUs(us); }
        void sleepMs(unsigned ms) { hal.sleepMs(ms); }
    } owner;
    Gen2<Owner> driver;
public:
    explicit Standalone(Hal &hal):owner(hal),driver(owner) {}
    Progress start(const ControllerLoan &loan,const Resources &resources,const Route &route,
                   uint64_t now,unsigned selected,unsigned mapped,unsigned cc,const HostPolicy &policy) {
        if (driver.progress()!=Progress::idle || !policy.utmiAsPipe ||
            !owner.offer(loan,resources,route,now,selected,mapped,cc)) return driver.progress();
        const auto rc=driver.start(route,now,selected,mapped,cc,true,policy);
        if (rc==Progress::idle) owner.withdraw();
        return rc;
    }
    Progress poll(const Route &route,uint64_t now,unsigned selected,unsigned cc) {
        return driver.poll(route,now,selected,cc);
    }
    uint32_t lastPortStatus() const { return driver.lastPortStatus(); }
    bool withdraw() { return owner.withdraw(); }
    bool finish(bool stopped) { return driver.finish(stopped) && owner.free(); }
};
} // namespace y700
