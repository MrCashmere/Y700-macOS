// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "Combo.h"
#include "Cable.h"
#include "Display.h"
#include "Y700PhyPower.h"

extern "C" bool y700_dp_sound(unsigned action);
namespace y700dock {
static Cable loans;

// The DP PM child keeps the parent's PHY domain awake. The scan worker
// owns COM and DP LINK. The host only borrows the independent USB PCS.
struct LiveDock {
    sm8750dpbridge::DpBridge &bridge;
    unsigned revoked=0;
    Combo<LiveDock> combo;
    Permit permit{};
    uint64_t cable=0, serial=0, video=0;
    y700dpa::Display<LiveDock> packets;
    y700dpa::Link audio{};
    bool shared=false, announced=false, paused=false;
    explicit LiveDock(sm8750dpbridge::DpBridge &b):bridge(b),combo(*this,revoked),packets(*this) {}

    uint32_t rd(uint64_t a) {return bridge.dockRead(a);}
    void wr(uint64_t a,uint32_t v) {bridge.dockWrite(a,v);}
    void delayUs(unsigned us) {IODelay(us);}
    bool glueClocked() {return y700_dp_usb_config()!=~0u;}
    bool comboHeld(uint64_t id) {return id && id==cable;}
    bool comboCurrent(uint64_t id) {return comboHeld(id) && bridge.sameConnection() && y700_dp_current();}
    uint32_t gcc(uint32_t off) {return rd(hw::kGcc+off);}
    void gccWrite(uint32_t off,uint32_t v) {wr(hw::kGcc+off,v);}
    void udelay(uint32_t us) {delayUs(us);}
    uint32_t tcsrUsb3() {return rd(hw::kTcsrUsb3ClkRef);}
    void tcsrUsb3Write(uint32_t v) {wr(hw::kTcsrUsb3ClkRef,v);}

    bool open(const sm8750dp::PortState &p) {
        if (!bridge.init()) return false;
        if (!cable && sm8750dp::plugPlan(p).usb3 && (p.pin==4 || p.pin==6)) {
            cable=++serial;
            if (comboCurrent(cable) && glueClocked() && y700dp::phyPower(*this) &&
                combo.open(cable,p.orientation)) {
                shared=true;
                // Publish only after common RESET, orientation and both
                // mode bits read back. USB can join during AUX training.
                if (!loans.offer(p.pin,p.orientation+1)) return false;
            } else {
                if (!combo.close()) return false;
                cable=0; // warm firmware routing may still support RGB
            }
        }
        return !shared || combo.ready();
    }
    bool prepare(const sm8750dp::PortState &p) {
        if (!open(p) || !bridge.displayReady()) return false;
        ++video;
        if (shared) {
            permit={cable,video,p.pin,unsigned(p.orientation)+1};
            bridge.bindShared(permit);
        }
        bridge.grantDsc(shared && sm8750dpout::reservePair(cable));
        return true;
    }
    bool close() {
        if (!loans.retire() || !combo.close()) return false;
        sm8750dpout::releasePair();
        shared=false;
        cable=0;
        permit={};
        return true;
    }
    bool accessible(const y700dpa::Link &l) {
        return l.generation==video && bridge.clocked() && bridge.displayReady();
    }
    bool current(const y700dpa::Link &l) {
        return accessible(l) && bridge.sameConnection() && bridge.linkUp() && y700_dp_current();
    }
    bool startSound() {
        if (announced) return packets.streaming(audio);
        size_t n=0;
        auto *edid=bridge.audioEdid(n);
        if (!y700dpa::acceptsStereo(edid,n)) {stopSound(); return false;}
        audio={bridge.trainedLink(),video,1,true,true,true};
        if (packets.start(audio) && y700_dp_sound(1)) {
            paused=false;
            return announced=true;
        }
        stopSound();
        return false;
    }
    bool stopSound(bool retime=false) {
        if (announced || paused) {
            if (!y700_dp_sound(retime?2:0)) return false;
            announced=false;
            paused=retime;
        }
        return packets.restore(audio);
    }
};
}
extern "C" uint64_t y700_dock_available() {return y700dock::loans.available();}
extern "C" bool y700_dock_pin(uint64_t ticket) {return y700dock::loans.pin(ticket);}
extern "C" bool y700_dock_unpin(uint64_t ticket) {return y700dock::loans.unpin(ticket);}
