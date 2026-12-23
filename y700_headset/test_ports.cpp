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
    constexpr unsigned accessory=(6u<<29)|(1u<<19);
    constexpr unsigned host=(2u<<29)|(1u<<19)|(1u<<21);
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
