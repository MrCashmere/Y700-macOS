// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <stdint.h>
// ABI used by the UCSI worker and the DSP worker. Jack values match FSA4480 reg 17h.
using Y700AudioChange = int (*)(unsigned quiesce, unsigned port, unsigned jack);
extern "C" void y700_audio_register(Y700AudioChange);
extern "C" int y700_accessory_switch(unsigned port, unsigned mode);
extern "C" int y700_accessory_poll(unsigned port, unsigned resume);

namespace y700audio {
enum Mode : unsigned { Usb, Analog, Dp, Flipped };
enum Jack : unsigned { None=0, Empty=1, Stereo=2, Mic1=4, Mic2=8 };
constexpr bool hasMic(unsigned jack) { return jack==Mic1 || jack==Mic2; }

// SE5 is shared with the eUSB2 repeater. Acquire and restore it around each
// transaction, including the self-clearing jack detection poll.
template<class IO> struct Route {
    unsigned mode[2]{};
    unsigned owner=0;
    bool dirty[2]{};
    unsigned jackState=None;
    bool needsResume=false;

    static bool known(IO &io) {
        uint8_t id;
        return io.read(0,id) && (id&0xf8)==8; // onsemi, version 1
    }
    static bool readJack(IO &io, unsigned &jack) {
        uint8_t status;
        if (!io.read(0x17,status)) return false;
        jack=status&15;
        return jack==Empty || jack==Stereo || hasMic(jack);
    }
    static bool detect(IO &io, unsigned port, unsigned &jack) {
        uint8_t status;
        if (!io.read(0x12,status) || (status&3) || !io.allowed(port) ||
            !io.write(0x12,(status&0xfc)|1)) return false;
        for (unsigned n=0;n<50;++n) {
            io.sleep(2);
            if (!io.allowed(port) || !io.read(0x12,status)) return false;
            if (!(status&1)) break;
        }
        if ((status&1) || !readJack(io,jack)) return false;
        // Rev.4 Fig.4: an open circuit in both directions holds the previous
        // switch setting. Do not interpret the retained pole type as a plug.
        uint8_t r1,r2,high;
        if (!io.read(0x1a,r1) || !io.read(0x1b,r2) || !io.read(0x1d,high)) return false;
        if (high && r1>=high && r2>=high) jack=Empty;
        if (jack==Empty) return true;
        io.sleep(2);
        uint8_t pins;
        if (!io.read(6,status) || !io.read(7,pins)) return false;
        // A stereo status alone is insufficient: a missing AGND return or
        // active AUX switch must not be accepted as a headphone load.
        pins &= 63;
        if ((status&15)!=10) return false;
        if (jack==Stereo) return pins==0x02 || pins==0x10;
        return pins==(jack==Mic1 ? 0x11 : 0x0a);
    }
    bool select(IO &io, unsigned port, unsigned to, unsigned &jack, bool &touched) {
        uint8_t enable, status, pins;
        if (!io.read(4,enable)) return false;
        if (!io.read(5,pins)) return false;
        // Neither a stale audio event nor its error recovery owns live AUX.
        // 04h[6:5] enables the two SBU_H switches independently.
        if (to==Analog && ((enable&0x60) || !io.allowed(port))) return false;
        if (to==Usb && owner==port && (enable&0x60)) return true;
        if (to==Dp || to==Flipped || (to==Usb && (mode[port-1]>=Dp || (enable&0x60)))) {
            // TB322FC: open the crossbar, select polarity, wait 50 us,
            // then re-enable. An existing correct route needs no break.
            const uint8_t control=to==Flipped ? 0x78 : 0x18;
            const uint8_t target=to==Usb ? 0x98 : 0xf8;
            if (enable!=target || pins!=control) {
                touched=true;
                if (!io.write(4,0x80) || !io.write(5,control)) return false;
                io.delay(50);
                if (!io.write(4,target)) return false;
            }
            // USB D+/D- and the SBU switch have independent settling
            // times. AUX needs the matching SBU pair, even with USB idle.
            io.delay(250);
            if (!io.read(4,enable) || enable!=target ||
                !io.read(5,pins) || pins!=control) return false;
            const unsigned expected=to==Usb ? 0 : to==Dp ? 0x23 : 0x1c;
            for (unsigned i=0;i<6;++i) {
                if (i) io.sleep(1);
                if (!io.read(6,status) || !io.read(7,pins)) return false;
                if ((pins&63)==expected && (to!=Usb || (status&15)==5)) return true;
            }
            return false;
        }
        bool keepUsb = to==Usb && (enable&0x18)==0x18 && (pins&0x18)==0x18;
        touched=true;
        if (!io.write(4,keepUsb ? 0x98 : 0x80)) return false;
        io.delay(40);
        if (to==Analog && !io.allowed(port)) return false;
        if (!io.write(5,to==Analog ? 0 : 0x18) ||
            (to==Analog && !io.allowed(port)) ||
            !io.write(4,to==Analog ? 0x99 : 0x98)) return false;
        io.delay(250);
        if (to==Analog) return detect(io,port,jack);
        if (!io.read(6,status) || !io.read(7,pins)) return false;
        return (status&15)==5 && !(pins&63);
    }
    int publish(unsigned port, unsigned jack, Y700AudioChange change) {
        jackState=jack;
        return jack==Empty ? change(0,0,0) : change(0,port,jack);
    }
    int poll(IO &io, unsigned port, bool resume, Y700AudioChange change) {
        if (!port || port>2 || owner!=port || !change || dirty[port-1] || !io.allowed(port)) return 0;
        needsResume |= resume;
        if (!known(io)) return 1; // transient contention, no changes
        uint8_t enable;
        if (!io.read(4,enable)) return 1;
        if (enable&0x60) return 0;
        unsigned jack=None;
        if (jackState==Empty && !needsResume) {
            // Neither internal speaker nor internal mics pass through this FSA.
            if (!detect(io,port,jack) || jack==Empty) return io.allowed(port);
            if (!io.allowed(port)) return 0;
            if (!change(1,0,0)) return 1;
        } else {
            // 12h[0] momentarily opens both channels. Active streams permit
            // read-only observations until the chip itself reports a change.
            int paused=change(needsResume ? 3 : 2,0,0);
            if (paused==2) {
                unsigned confirm;
                if (!readJack(io,jack) || jack==jackState) return 1;
                io.sleep(25);
                if (!readJack(io,confirm) || confirm!=jack || !change(1,0,0)) return 1;
            } else if (!paused) return 1;
            bool touched=false;
            const bool ok=io.allowed(port) && (needsResume
                ? select(io,port,Analog,jack,touched) : detect(io,port,jack));
            if (!ok) {
                // Detection may already have altered the switch. Don't resume
                // the old external mic graph into an unverified pinout.
                publish(port,Empty,change);
                return 0;
            }
            needsResume=false;
        }
        if (!io.allowed(port)) {
            publish(port,Empty,change);
            return 0;
        }
        return publish(port,jack,change);
    }
    int apply(IO &io, unsigned port, unsigned to, Y700AudioChange change) {
        if (port<1 || port>2 || to>Flipped || (port==2 && to>=Dp)) return 0;
        auto index=port-1;
        if (to==Analog && !io.allowed(port)) return 0;
        if (dirty[index] && to!=Usb) return 0;
        if (mode[index]==to && !dirty[index]) return 1;
        if (mode[index]!=Usb && to!=Usb) return 0; // break before make
        const bool audio = owner==port || to==Analog;
        if (audio && (!change || (owner && owner!=port))) return 0;
        if (!known(io)) return 0;
        bool paused=owner==port && jackState!=Empty;
        if (paused && !change(1,0,0)) return 0;
        unsigned jack=None;
        bool touched=false;
        bool ok=select(io,port,to,jack,touched);
        if (to!=Usb && !ok && !touched) return 0;
        if (to==Analog && !io.allowed(port)) ok=false;
        if (ok && to==Analog && jack!=Empty) {
            paused=change(1,0,0);
            // The DSP drain can take several seconds. UCSI may already have
            // replaced this accessory with a charger, dock or data device.
            ok=paused && io.allowed(port) && publish(port,jack,change);
        }
        if (!ok) {
            // An unconfirmed switch stays unavailable until USB restore succeeds.
            dirty[index]=!select(io,port,Usb,jack,touched);
            if (!dirty[index]) mode[index]=Usb;
            if (audio) { owner=0; jackState=None; needsResume=false; if (paused) change(0,0,0); }
            return 0;
        }
        dirty[index]=false;
        mode[index]=to;
        if (audio) {
            owner=to==Analog ? port : 0;
            jackState=jack; needsResume=false;
            if (!owner && paused) change(0,0,0);
        }
        return 1;
    }
};
}
