// SPDX-License-Identifier: GPL-2.0-only
// A single serialized worker drives display, SS and DP audio. The existing
// two-port data selector remains the sole authority over the USB controller.
#pragma once
#include "Combo.h"
#include "../dp_audio/Output.h"
#include "Y700Dp.h"

namespace y700dock {
struct Power {
    // Owner has reserved the combination PHY, with no previous display or SS
    // user. It retains these votes through close(), even after a detach.
    bool reserved=false, l2d=false, l3g=false, awake=false, idle=false;
};
struct Data {
    unsigned selected=0,cc=0;
    uint64_t route=0; // changes on every USB selector handoff, including ABA
    bool released=false, locked=false;
};

template<class Hal,class Bridge> class Dock {
    using Progress=y700::Progress;
    using Phase=y700dpa::Phase;
    Hal &h;
    Bridge &bridge;
    unsigned revoked=0;
    Combo<Hal> combo;
    erhaidpext::Catalog modes{};
    y700dp::Lease lease{};
    sm8750dp::PortState port{};
    sm8750ucsi::PortNotification pan{};
    Sm8750PortEvent pending{};
    y700::Route route{};
    Permit permit{};
    uint64_t cable=0, lastCable=0, videoSerial=0, dataTicket=0, lastData=0;
    uint32_t sequence=0, epoch=1;
    uint32_t lastUsbSeq=0;
    bool shared=false, seen=false, video=false, recycle=false, usbStop=false;
    bool needPan=false, irq=false;
    bool replay(const Sm8750PortEvent &raw) const {
        if (!pending.length || raw.sequence!=pending.sequence || raw.length!=pending.length)
            return false;
        for (unsigned i=0;i<raw.length;++i) if (raw.data[i]!=pending.data[i]) return false;
        return true;
    }
    bool live() const { return cable && !__atomic_load_n(&revoked,__ATOMIC_ACQUIRE); }
    bool valid() { return live() && h.comboCurrent(cable) && (!shared || combo.ready()); }
    void retireVideo() {
        if (recycle) return;
        recycle=true;
        audio.withdraw();
        __atomic_add_fetch(&epoch,1u,__ATOMIC_ACQ_REL);
    }
    struct UsbIO {
        Dock &d;
        bool held=false;
        bool pinned() {
            return held && d.h.comboHeld(d.cable) && d.h.dataHeld(d.cable,d.dataTicket);
        }
        bool allowed(const y700::Session &s) {
            return d.shared && !d.usbStop && d.dataTicket && s.dsp==0 &&
                   s.sharedPin==d.port.pin && s.cc==unsigned(d.port.orientation)+1 &&
                   s.generation==d.route.epoch && d.h.dataCurrent(d.cable,d.dataTicket) && d.valid();
        }
        bool tryPin(const y700::Session &s) {
            if (held || !allowed(s) || !d.h.dataHeld(d.cable,d.dataTicket)) return false;
            return held=true;
        }
        bool current(const y700::Session &s) { return pinned() && allowed(s); }
        bool unpin() {
            if (!pinned()) return false;
            held=false;
            return true;
        }
        uint32_t rd(uint64_t a) {return d.h.rd(a);}
        void wr(uint64_t a,uint32_t v) {d.h.wr(a,v);}
        bool glueClocked() {return pinned() && d.h.glueClocked();}
        void delayUs(unsigned us) {d.h.delayUs(us);}
        void sleepMs(unsigned ms) {d.h.sleepMs(ms);}
    } io;
    y700::Gen2<UsbIO> usb;
    struct AudioIO {
        Dock &d;
        bool current(uint64_t id,uint64_t dsp) {
            return d.video && !d.recycle && d.permit.display==id && d.valid() &&
                   d.lease.current(d.port) && d.h.framebufferReady(d.cable) && d.h.dspCurrent(dsp);
        }
        bool linkClocked(uint64_t id) {
            // Cleanup only needs the original mapping, not a live HPD signal.
            return id && d.permit.display==id && d.h.comboHeld(d.cable) && d.h.linkClocked(d.cable);
        }
        bool dspGone(uint64_t id) {return d.h.dspGone(id);}
        bool clean(const void *p,unsigned n) {return d.h.clean(p,n);}
        uint32_t rd(uint64_t a) {return d.h.rd(a);}
        void wr(uint64_t a,uint32_t v) {d.h.wr(a,v);}
    } sound;
    y700dpa::Output<AudioIO> audio;
    bool stopVideo() {
        if (audio.state()!=Phase::idle) {audio.withdraw(); return false;}
        if (lease.lanes) {
            if (!h.comboHeld(cable) || !h.displayAccessible(cable)) return false;
            bridge.reconcile(port,false,false);
            if (bridge.linkUp()) return false;
            lease.release();
        }
        video=false;
        permit={};
        modes={};
        recycle=irq=false;
        return true;
    }
    bool acceptData(const Sm8750UsbcObservation &o,const uint32_t *presence,uint64_t now,Data data) {
        if (!shared || needPan || !valid() || data.selected!=1 || !data.locked ||
            !data.route || data.cc!=unsigned(port.orientation)+1 || !h.dataCurrent(cable,data.route))
            return false;
        if (presence && route.counted &&
            route.detaches!=erhaipower::UsbcPresence::detaches(*presence)) {
            // A confirmed physical replug needs another long-edge report.
            needPan=true;
            route.invalidate();
            route.detaches=erhaipower::UsbcPresence::detaches(*presence);
            return false;
        }
        const auto old=route.epoch;
        if (!route.status(o,now,data.selected,presence)) return false;
        // UCSI also bumps generation when the original selector changes
        // connectors. Never inherit an active loan across that boundary.
        // A new loan may rejoin the still-current, separately pinned dock.
        if (io.held && route.epoch!=old) return false;
        if (!route.permit) {
            // The full, board-validated D/F report is retained verbatim.
            route.witnesses.pan=pan;
            route.witnesses.panSeen=route.permit=true;
            route.notified=now;
        }
        y700::Session s{};
        return route.session(s,now,1,true,true,data.cc) && y700::matches(s,pan,0,route.epoch);
    }
public:
    Dock(Hal &hw,Bridge &dp):h(hw),bridge(dp),combo(hw,revoked),io{*this},usb(io),sound{*this},audio(sound) {}
    Dock(const Dock &)=delete;
    Dock &operator=(const Dock &)=delete;
    bool active() const {return cable!=0;}
    bool draining() const {return active() && !live();}
    bool mixed() const {return live() && shared;}
    bool displaying() const {return live() && video && !recycle;}
    bool dataFree() const {return !io.held && usb.progress()==Progress::idle;}
    Progress speed() const {return usb.progress();}
    Phase audioPhase() const {return audio.state();}
    uint64_t videoGeneration() const {return displaying()?permit.display:0;}
    const erhaidpext::Catalog *catalog() const {return displaying()?&modes:nullptr;}

    // Caller tags the raw DSP report at receipt with its Alt Mode generation.
    // An HPD-low D/F dock still has an independent USB link.
    bool open(uint64_t ticket,const Sm8750PortEvent &raw,unsigned cc,Power power) {
        if (active() || !ticket || ticket<=lastCable || !power.reserved || !power.l2d ||
            !power.l3g || !power.awake || !power.idle || !h.comboHeld(ticket) ||
            !h.comboCurrent(ticket) || raw.length!=sm8750dp::kNotifyBytes ||
            (seen && int32_t(raw.sequence-sequence)<=0 && !replay(raw))) return false;
        const auto e=sm8750dp::decodePortEvent(raw.data,raw.length);
        if (!e.valid || e.port || !e.dp || (e.svidPayload && e.svidPayload!=e.svid) ||
            e.orientation>1 || cc!=unsigned(e.orientation)+1)
            return false;
        sm8750dp::PortState p{};
        sm8750dp::portStep(p,e);
        const auto plan=sm8750dp::plugPlan(p);
        if (!plan.drive || !p.attached || p.mux!=(plan.usb3?sm8750dp::kMuxUsb3Dp:sm8750dp::kMuxDp4))
            return false;
        pan=sm8750ucsi::decodePort(raw.data,raw.length);
        sequence=raw.sequence; seen=true; pending={};
        cable=lastCable=ticket;
        port=p; shared=plan.usb3;
        lastData=dataTicket=0; lastUsbSeq=0; usbStop=needPan=irq=false; route={};
        __atomic_store_n(&revoked,0u,__ATOMIC_RELEASE);
        if ((shared && !combo.open(ticket,e.orientation)) || !valid()) {
            withdraw();
            close(); // a failed restore keeps active() true for a later retry
            return false;
        }
        return true;
    }
    bool notice(uint64_t ticket,const Sm8750PortEvent &raw) {
        if (!live() || ticket!=cable || int32_t(raw.sequence-sequence)<=0) return false;
        if (raw.length!=sm8750dp::kNotifyBytes) return false;
        auto e=sm8750dp::decodePortEvent(raw.data,raw.length);
        if (!e.valid || e.port!=0) return false; // other-port events belong to the existing selector
        sequence=raw.sequence;
        if (!e.dp || (e.svidPayload && e.svidPayload!=e.svid) || e.pin!=port.pin ||
            e.orientation!=port.orientation || e.mux!=port.mux) {
            // The only report of a new pin assignment can arrive while the
            // old owner is active. Allow exactly this frame after full drain.
            pending=raw;
            withdraw();
            return true;
        }
        if (e.hpd!=port.hpd) retireVideo();
        else if (video && e.hpd && e.irq) irq=true;
        sm8750dp::portStep(port,e);
        pan=sm8750ucsi::decodePort(raw.data,raw.length);
        if (needPan) {
            route.witnesses.panSeen=route.permit=false;
            needPan=false;
        }
        return true;
    }
    // May run from a cancellation callback. Never performs MMIO.
    void withdraw() {
        __atomic_store_n(&revoked,1u,__ATOMIC_RELEASE);
        __atomic_add_fetch(&epoch,1u,__ATOMIC_ACQ_REL);
        audio.withdraw();
    }

    Progress startUsb(const host::ControllerLoan &loan,Data data,const Sm8750UsbcObservation &o,
                      uint64_t now,const uint32_t *presence=nullptr,host::HostPolicy policy={}) {
        if (!dataFree() || !data.released || !data.locked || data.route<=lastData ||
            (lastData && int32_t(o.seq-lastUsbSeq)<=0) ||
            loan.phase!=host::LoanPhase::starting || !loan.latched || loan.diagnostic ||
            !policy.utmiAsPipe || !acceptData(o,presence,now,data)) return usb.progress();
        dataTicket=lastData=data.route;
        lastUsbSeq=o.seq;
        usbStop=false;
        return usb.start(route,now,data.selected,0,data.cc,true,policy);
    }
    Progress pollUsb(Data data,const Sm8750UsbcObservation &o,uint64_t now,const uint32_t *presence=nullptr) {
        if (dataFree() || usb.progress()==Progress::blocked) return usb.progress();
        if (data.route!=dataTicket || !acceptData(o,presence,now,data)) usbStop=true;
        else lastUsbSeq=o.seq;
        return usb.poll(route,now,data.selected,data.cc);
    }
    // This is the entire USB handoff. Never wait for HPD to fall, cancel
    // audio, release the DP AUX switch or touch the other port's selector.
    bool returnUsb(bool hostStopped) {
        usbStop=true;
        if (!usb.finish(hostStopped)) return false;
        dataTicket=0;
        return dataFree();
    }

    // Called on HPD, mode changes and after audio drain. No retraining
    // while an audio client can still write the previous main link.
    bool display(erhaidpext::Timing want={},bool restart=false) {
        if (!valid()) {withdraw(); return false;}
        if (restart || (lease.lanes && !lease.current(port)) ||
            (video && (!bridge.linkUp() || !h.framebufferReady(cable)))) retireVideo();
        if (video && !recycle && want.id) {
            const auto *requested=modes.find(want.id);
            if (!requested || !(*requested==want)) return false;
            if (modes.activeId!=want.id) retireVideo();
        }
        if (irq && video && !recycle) {
            if (!h.displayAccessible(cable)) return false;
            irq=false;
            // A healthy IRQ must not tear down a running stream. Probe AUX
            // without letting hpd() retrain under a live audio transaction.
            if (!bridge.healthyIrq() || !valid() || !lease.current(port)) retireVideo();
        }
        if ((recycle || !port.hpd) && !stopVideo()) return false;
        if (!port.hpd || !y700dp::route(port) || !valid() || !h.displayAccessible(cable)) return false;
        if (video) return true;
        if (activate(want)) return true;
        // A previously selected raster may no longer fit the negotiated
        // lane budget. Retry the EDID default once, after full DP teardown.
        return want.id && !lease.lanes && valid() && activate({});
    }
private:
    bool activate(erhaidpext::Timing want) {
        if (!h.framebufferReady(cable) || !h.displayAccessible(cable)) return false;
        if (!lease.acquire(port)) return false;
        permit={cable,++videoSerial,port.pin,unsigned(port.orientation)+1};
        bridge.bindEpoch(&epoch,__atomic_load_n(&epoch,__ATOMIC_ACQUIRE));
        bridge.bindShared(permit);
        bridge.setEnableMode(3); // DPU scanout, as in Sm8750Dp::start
        bridge.choose(want,false);
        if (valid() && lease.current(port)) bridge.reconcile(port,true,false);
        const auto trained=bridge.trainedLink();
        if (!valid() || !lease.current(port) || !h.framebufferReady(cable) ||
            !bridge.linkUp() || !sm8750dp::validDpLink(trained) ||
            trained.lanes>lease.lanes || bridge.activeMode()!=3 || !bridge.catalog(modes)) {
            recycle=true;
            stopVideo();
            return false;
        }
        modes.generation=uint32_t(permit.display);
        video=true;
        return true;
    }
public:
    bool startAudio(y700dpa::Resources r,Sm8750OutputSink source,int volume,bool muted) {
        if (!displaying() || irq || !valid() || !lease.current(port) || !bridge.linkUp() ||
            !h.dspCurrent(r.dspGeneration)) return false;
        r.link={bridge.trainedLink(),permit.display,1,true,true,true};
        r.edid=bridge.audioEdid(r.bytes);
        r.dpHeld=true;
        return audio.start(r,source,volume,muted);
    }
    unsigned nextAudio(y700dpa::Packet &p,uint64_t ms,uint64_t ticks) {return audio.next(p,ms,ticks);}
    bool receiveAudio(const uint8_t *p,unsigned n,uint64_t ticks) {return audio.receive(p,n,ticks);}
    void audioSendFailed() {audio.sendFailed();}
    void stopAudio() {audio.stop();}
    void volume(int percent,bool muted) {audio.volume(percent,muted);}
    bool recovered() {return audio.recovered();}
    bool needsDspRecovery() const {return audio.needsDspRecovery();}

    // Retry until true. The caller can complete returnUsb independently
    // while callbacks finish the DSP shutdown or video clocks recover.
    bool close() {
        if (!active()) return true;
        withdraw();
        if (!stopVideo() || !dataFree() || (shared && !combo.close())) return false;
        cable=0; shared=false; port={}; pan={}; route={};
        return true;
    }
};
} // namespace y700dock
