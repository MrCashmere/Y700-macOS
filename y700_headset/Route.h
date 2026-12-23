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

    enum Device { Unknown, Fsa4480, Dio4480 };
    // Pin each identity through failed restores. Only analog DIO sessions
    // need a reset on exit, never DP, the other port or an unused switch.
    Device devices[2]{};
    bool dioAudio[2]{};
    static Device identify(IO &io) {
        uint8_t id;
        if (!io.read(0,id)) return Unknown;
        if (id==0xf1) return Dio4480; // DIO4480 Rev 1.2, p.13
        return (id&0xf8)==8 ? Fsa4480 : Unknown; // onsemi, version 1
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
    static bool dioReady(IO &io, unsigned port, unsigned jack) {
        unsigned confirm;
        uint8_t enable,status,pins;
        if (!io.allowed(port) || !readJack(io,confirm) || confirm!=jack ||
            !io.read(4,enable) || (enable&0x60)) return false;
        if (jack==Empty) return true;
        if ((enable&0x99)!=0x99 || !io.read(6,status) || !io.read(7,pins) ||
            (status&15)!=10) return false;
        // DIO4480 Rev 1.2 pp.17-18,21-22. The optional sense path must
        // follow AGND. After the board's three-pole fix AGND is SBU2,
        // regardless of whether the switch leaves MIC physically open.
        const unsigned sense=status&0x30;
        if (sense && sense!=(jack==Mic2 ? 0x10 : 0x20)) return false;
        pins&=63;
        if (jack==Stereo) return pins==0x10 || pins==0x11;
        return (enable&2) && pins==(jack==Mic1 ? 0x11 : 0x0a);
    }
    static bool detectDio(IO &io, unsigned port, unsigned &jack, bool init) {
        auto set=[&](uint8_t reg,uint8_t value) {
            return io.allowed(port) && io.write(reg,value);
        };
        auto wait=[&](unsigned ms) {
            io.sleep(ms);
            return io.allowed(port);
        };
        uint8_t value=0;
        if (init) {
            // TB322FC vendor_boot main/sub analog setup for ID F1. These
            // thresholds and ramp controls are not the onsemi defaults.
            if (!set(0x1e,1) || !wait(1)) return false;
            for (uint8_t reg=8;reg<=12;++reg)
                if (!set(reg,0x4f) || !io.read(reg,value) || value!=0x4f) return false;
            if (!set(0x1c,0) || !set(4,0x9f) || !set(5,0)) return false;
        } else if (!io.read(0x12,value) || value!=0x0c) return false;
        if (!set(0x12,0x0d)) return false;
        for (unsigned n=0;n<10;++n) {
            if (!wait(5) || !io.read(0x12,value)) return false;
            if (value==0x0c) break;
        }
        // Allow the slow AGND ramp, then require two consistent reports.
        // No SE5 guard is held over sleeps. Never use FSA-only 1Ah/1Bh.
        if (value!=0x0c) return false;
        for (unsigned i=0;i<6;++i) if (!wait(10)) return false;
        if (!readJack(io,jack) || !io.read(4,value) || (value&0x60)) return false;
        if (jack==Stereo) {
            // Original three-pole workaround. Keep the codec's microphone
            // internal, even if SBU1 remains connected to the MIC contact.
            if (!set(4,0x87) || !wait(1) || !set(5,7) || !wait(5) ||
                !set(4,0x9f) || !wait(5)) return false;
        }
        return wait(25) && dioReady(io,port,jack);
    }
    bool select(IO &io, unsigned port, unsigned to, unsigned &jack, bool &touched, bool dio=false) {
        uint8_t enable, status=0, pins;
        if (!io.read(4,enable)) return false;
        if (!io.read(5,pins)) return false;
        // Neither a stale audio event nor its error recovery owns live AUX.
        // 04h[6:5] enables the two SBU_H switches independently.
        if (to==Analog && ((enable&0x60) || !io.allowed(port))) return false;
        if (dio && to==Analog) {
            touched=dioAudio[port-1]=true;
            return detectDio(io,port,jack,true);
        }
        if (to==Usb && (owner==port || dioAudio[port-1]) && (enable&0x60)) return true;
        if (dio && to==Usb && dioAudio[port-1]) {
            // Cancel even a timed-out automatic detection before handing
            // the USB pair back. A late completion could steal the route.
            if (!io.write(0x1e,1)) return false;
            io.sleep(1);
            if (!io.read(0x12,status) || (status&0x0d) || !io.read(4,enable) ||
                (enable&0x60) || !io.read(5,pins)) return false;
        }
        // DIO rollback also follows this sequence if the failed transaction
        // left 04h at 80h and the software mode has not yet changed.
        if (dio || to==Dp || to==Flipped || (to==Usb && (mode[port-1]>=Dp || (enable&0x60)))) {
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
            // DIO4480 Rev 1.2, pp.17-18: 07h reports SBU2 in [5:3] and
            // SBU1 in [2:0]. 06h describes the separate USB pair.
            const unsigned expected=to==Usb ? 0 : to==Dp ? 0x23 : 0x1c;
            for (unsigned i=0;i<6;++i) {
                if (i) io.sleep(1);
                if ((!dio || to==Usb) && !io.read(6,status)) return false;
                if (!io.read(7,pins)) return false;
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
        const auto device=identify(io);
        if (device!=devices[port-1]) return 1; // transient contention, no changes
        const bool dio=device==Dio4480;
        uint8_t enable;
        if (!io.read(4,enable)) return 1;
        if (enable&0x60) return 0;
        unsigned jack=None;
        if (jackState==Empty && !needsResume) {
            // Neither internal speaker nor internal mics pass through this FSA.
            if (dio) {
                if (!detectDio(io,port,jack,false)) return 0;
            } else if (!detect(io,port,jack)) return io.allowed(port);
            if (jack==Empty) return io.allowed(port);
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
                ? select(io,port,Analog,jack,touched,dio)
                : dio ? detectDio(io,port,jack,false) : detect(io,port,jack));
            if (!ok) {
                // Detection may already have altered the switch. Don't resume
                // the old external mic graph into an unverified pinout.
                publish(port,Empty,change);
                return 0;
            }
            needsResume=false;
        }
        if ((dio && !dioReady(io,port,jack)) || !io.allowed(port)) {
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
        const auto device=identify(io);
        const bool dio=device==Dio4480;
        if (device==Unknown || (to==Usb && device!=devices[index])) return 0;
        bool paused=owner==port && jackState!=Empty;
        if (paused && !change(1,0,0)) return 0;
        unsigned jack=None;
        bool touched=false;
        bool ok=select(io,port,to,jack,touched,dio);
        if (to!=Usb && !ok && !touched) return 0;
        if (to==Analog && !io.allowed(port)) ok=false;
        if (ok && to==Analog && jack!=Empty) {
            paused=change(1,0,0);
            // The DSP drain can take several seconds. UCSI may already have
            // replaced this accessory with a charger, dock or data device.
            ok=paused && (!dio || dioReady(io,port,jack)) && io.allowed(port) &&
               publish(port,jack,change);
        }
        if (!ok) {
            // An unconfirmed switch stays unavailable until USB restore succeeds.
            dirty[index]=!select(io,port,Usb,jack,touched,dio);
            devices[index]=dirty[index] ? device : Unknown;
            if (!dirty[index]) { mode[index]=Usb; dioAudio[index]=false; }
            if (audio) { owner=0; jackState=None; needsResume=false; if (paused) change(0,0,0); }
            return 0;
        }
        dirty[index]=false;
        devices[index]=to==Usb ? Unknown : device;
        if (to==Usb) dioAudio[index]=false;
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
