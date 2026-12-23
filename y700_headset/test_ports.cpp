// SPDX-License-Identifier: GPL-2.0-only
// Run both actual state machines together, replacing only locks and the I2C device.
#define PORT_MODEL
#define main standalone_switch_tests
#include "test.cpp"
#undef main
#include "../y700_peripherals/ports.cpp"

extern "C" void *IOLockAlloc() {static int m; return &m;}
extern "C" void IOLockFree(void *) {}
extern "C" void IOLockLock(void *) {}
extern "C" void IOLockUnlock(void *) {}
Fsa chip[2];
Route<Fsa> hardware;
extern "C" int y700_accessory_switch(unsigned port,unsigned mode) {
    return hardware.apply(chip[port-1],port,mode,commit);
}
extern "C" int y700_accessory_poll(unsigned port,unsigned resume) {
    return hardware.poll(chip[port-1],port,resume,commit);
}
int main() {
    constexpr unsigned connected=1u<<19, source=1u<<20, usb=1u<<21, alt=1u<<22;
    constexpr unsigned plain=(6u<<29)|connected;
    constexpr unsigned pd=3u<<16, typeC=1u<<16;
    constexpr unsigned accessory=plain|source|typeC;
    constexpr unsigned host=(2u<<29)|connected|usb|source|typeC;
    constexpr unsigned charger=(2u<<29)|connected|pd;
    constexpr unsigned dock=charger|usb|alt;
    constexpr unsigned digitalDac=host;
    constexpr unsigned pc=(1u<<29)|connected|usb|pd;
    for (auto &c : chip) c.grant=&y700_audio_mask;
    const unsigned digital[]={charger,dock,pc,digitalDac,plain|usb,plain|alt,
                              plain|pd,plain|source|pd,plain|typeC,accessory&~connected};
    for(unsigned p=1;p<=2;++p) {
        for (auto report : digital) {
            y700_port_status(p,report);
            reconcile(true,true);
            assert(!hardware.owner && !activePort && !chip[p-1].operations);
        }
        y700_port_status(p,0);
    }
    // Sink PD on the other connector, even when its partner type resembles a
    // host, must not take the analogue grant or cause a write to its FSA.
    for(unsigned p=1;p<=2;++p) {
        unsigned other=3-p;
        auto writes=chip[other-1].writes;
        y700_port_status(other,charger);
        auto grant=y700_audio_epoch[p-1];
        y700_port_status(p,plain);
        y700_port_status(p,plain);
        assert(activePort==p && externalMic);
        for(auto report:digital) {
            y700_port_status(other,report);
            assert(activePort==p && chip[other-1].writes==writes);
        }
        assert(y700_audio_epoch[p-1]==grant);
        y700_port_status(p,dock);
        assert(y700_audio_epoch[p-1]==grant+1);
        assert(!activePort && !muted && chip[p-1].r[4]==0x98);
        y700_port_status(p,0);
        y700_port_status(other,0);
    }
    puts("PASS no analog claim for PD, USB docks, digital audio or mixed roles on either port");
    y700_port_status(1,host);
    assert(y700_dp_acquire(0,4));
    y700_port_status(2,accessory);
    assert(y700_dp_current() && activePort==2 && externalMic);
    y700_port_status(1,accessory);
    assert(!y700_dp_current() && activePort==2);
    y700_dp_release();
    assert(activePort==2);
    y700_port_status(2,0);
    assert(activePort==1 && !y700_dp_acquire(1,2));
    y700_port_status(1,0);
    assert(!activePort && !muted);
    chip[0].jack=1;
    y700_port_status(1,accessory);
    assert(!activePort && hardware.owner==1);
    chip[0].jack=2;
    reconcile(true,false);
    assert(activePort==1 && !externalMic);
    chip[0].jack=4;
    reconcile(true,true);
    assert(activePort==1 && externalMic);
    chip[0].jack=1;
    reconcile(true,false);
    assert(!activePort && hardware.owner==1);
    chip[0].jack=2;
    reconcile(true,false);
    assert(activePort==1 && !externalMic);
    y700_port_status(1,host);
    assert(!activePort && y700_dp_acquire(1,2) && chip[0].r[7]==0x1c);
    y700_dp_release();
    assert(!activePort && chip[0].r[7]==0 && !muted);
    puts("PASS UCSI worker + DP AUX + standby earphone takeover");
}
