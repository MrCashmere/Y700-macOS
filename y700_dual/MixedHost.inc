// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included after KernelHal. The normal USB worker still owns every role
// change, gadget release, Apple xHCI lifetime and the final reclaim.
struct MixedHost : KernelHal {
    y700::Route route{};
    uint64_t ticket=0, attempted=0, failed=0;
    bool held=false;
    y700::Gen2<MixedHost> usb{*this};
    unsigned cc() {
        const auto cfg=rd(sm8750hw::kTlmmGpio61);
        const auto io=rd(sm8750hw::kTlmmGpio61+4);
        if ((cfg&0x23c) || io==~0u) return 0; // GPIO input, never drive TLMM
        return 1+(io&1);
    }
    bool pinned() {return held;}
    bool current(const y700::Session &s) {
        return held && ticket && y700_dock_available()==ticket && y700_dp_current() &&
               s.generation==route.epoch && s.sharedPin==((ticket>>4)&15) &&
               s.cc==((ticket>>2)&3) && s.dsp==0;
    }
    bool tryPin(const y700::Session &s) {
        if (held || !y700_dock_pin(ticket)) return false;
        held=true;
        if (current(s)) return true;
        unpin();
        return false;
    }
    bool unpin() {
        if (!held || !y700_dock_unpin(ticket)) return false;
        held=false;
        return true;
    }
    bool observe(uint64_t now,unsigned orientation) {
        Sm8750UsbcObservation o{};
        Sm8750PortEvent raw{};
        uint32_t presence=0;
        sm8750_usbc_observation(&o);
        const auto old=route.epoch;
        if (!orientation || !ticket || y700_dock_available()!=ticket ||
            !dockPresence(&presence) || !route.status(o,now,1,&presence) ||
            (held && old!=route.epoch) || y700_dp_snapshot(&raw)!=1 ||
            raw.length!=sm8750dp::kNotifyBytes) return false;
        const auto pan=sm8750ucsi::decodePort(raw.data,raw.length);
        route.witnesses.pan=pan;
        route.witnesses.panSeen=route.permit=true;
        route.notified=now;
        y700::Session s{};
        return route.session(s,now,1,true,true,orientation) && s.sharedPin &&
               y700::matches(s,pan,0,route.epoch) && s.sharedPin==((ticket>>4)&15) &&
               s.cc==((ticket>>2)&3);
    }
    bool busy() const {return usb.progress()!=y700::Progress::idle;}
    bool start(const ControllerLoan &loan,SwitchResult &sw,const HostPolicy &policy) {
        if (loan.phase!=LoanPhase::starting || !loan.latched || loan.diagnostic ||
            gArgs.handoff!=6 || !policy.utmiAsPipe) return false;
        Sm8750UsbcObservation o{};
        sm8750_usbc_observation(&o);
        if (o.connector!=1 || !sm8750_usbc_observation_fresh(&o,nowMs())) return false;
        ticket=y700_dock_available();
        if (!ticket) {
            // Catch a D/F event racing the original gadget handoff. Do
            // not delay a plain USB or short-edge connection.
            Sm8750PortEvent raw{};
            if (y700_dp_snapshot(&raw)!=1 || raw.length!=sm8750dp::kNotifyBytes ||
                sm8750ucsi::decodePort(raw.data,raw.length).mux!=sm8750ucsi::kMuxUsb3Dp) return false;
            for (unsigned i=0;i<50 && !ticket;++i) {IOSleep(5); ticket=y700_dock_available();}
        }
        if (ticket && ticket==failed) return false;
        route={};
        attempted=ticket;
        const unsigned orientation=cc();
        const auto now=nowMs();
        if (!observe(now,orientation)) return false;
        auto state=usb.start(route,now,1,0,orientation,true,policy);
        if (state==y700::Progress::idle) return false;
        sw=usb.switchResult();
        note("Y700 D/F USB: cc=%u state=%u",orientation,unsigned(state));
        return true;
    }
    bool drain(bool present) {
        if (!busy()) {
            // A late DP notification may upgrade an empty long-edge
            // controller. Never evict a mounted USB2 device to change rate.
            auto next=y700_dock_available();
            if (present || !next || next==attempted) return false;
            Sm8750UsbcObservation o{};
            sm8750_usbc_observation(&o);
            if (o.connector!=1 || !sm8750_usbc_observation_fresh(&o,nowMs())) return false;
            attempted=next;
            return true;
        }
        const auto before=usb.progress();
        const auto orientation=cc();
        const auto now=nowMs();
        if (!observe(now,orientation)) return true;
        auto state=usb.poll(route,now,1,orientation);
        if (state!=before)
            note("Y700 D/F USB: %s PORTSC=%08x",state==y700::Progress::gen2?"Gen 2":
                 state==y700::Progress::gen1?"Gen 1":state==y700::Progress::training?"training":"drain",
                 usb.lastPortStatus());
        if (state!=y700::Progress::drain && state!=y700::Progress::blocked) return false;
        failed=ticket; // one USB2 fallback, no repeated link resets
        return true;
    }
    bool finish() {
        for (unsigned i=0;i<20;++i) {
            if (usb.finish(true) && !held) {ticket=0; return true;}
            IOSleep(5);
        }
        return false;
    }
};
MixedHost *mixed;
