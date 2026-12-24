// SPDX-License-Identifier: BSD-2-Clause-Patent
// Run the production host adapter against the xHCI/PHY model.
#include "test_usb_hardware.h"
#include "coexist/Combo.h"
#include "coexist/Cable.h"
#include "DpPort.h"
#include <Sm8750AdspContract.h>

namespace {
y700dock::Cable gate;
uint64_t ms=20;
unsigned cc=1;
Sm8750PortEvent raw{};
Sm8750UsbcObservation snapshot{};
uint32_t presence=2;
struct {unsigned handoff=6;} gArgs;
uint64_t nowMs() {return ms;}
void IOSleep(unsigned n) { ms+=n; }
void note(const char *,...) {}
int y700_dp_current() {return 1;}
bool dockPresence(uint32_t *p) {*p=presence; return true;}
int y700_dp_snapshot(Sm8750PortEvent *p) {*p=raw; return 1;}
struct KernelHal {
    static Hardware *hw;
    uint32_t rd(uint64_t a) {
        if (a==kTlmmGpio61) return 0;
        if (a==kTlmmGpio61+4) return cc-1;
        if (a==kGcc+kGccUsb3PhyGdsc+kGdscCfgOff) return kGdscPowerUpComplete;
        return hw->rd(a);
    }
    void wr(uint64_t a,uint32_t v) {hw->wr(a,v);}
    bool glueClocked() {return hw->glueClocked();}
    void sleepMs(unsigned n) {hw->sleepMs(n);}
    void delayUs(unsigned n) {hw->delayUs(n);}
    bool comboHeld(uint64_t t) {return t==1;}
    bool comboCurrent(uint64_t t) {return comboHeld(t);}
};
Hardware *KernelHal::hw;
#include "../y700_dual/MixedHost.inc"
}
extern "C" void sm8750_usbc_observation(Sm8750UsbcObservation *p) {*p=snapshot;}
extern "C" uint64_t y700_dock_available() {return gate.available();}
extern "C" bool y700_dock_pin(uint64_t ticket) {return gate.pin(ticket);}
extern "C" bool y700_dock_unpin(uint64_t ticket) {return gate.unpin(ticket);}
int main() {
    for(unsigned pin:{4u,6u}) for(unsigned dir:{1u,2u}) {
        Model model;
        Hardware hw(model);
        KernelHal::hw=&hw;
        hw.held=true;
        MixedHost adapter;
        mixed=&adapter;
        KernelHal hal;
        unsigned revoked=0;
        y700dock::Combo<KernelHal> combo(hal,revoked);
        auto original=hw.clock;
        assert(combo.open(1,dir-1) && gate.offer(pin,dir));
        raw={1,32,{12,128,0,0,2,0,0,0,0x16,0,1,0xff,0,0,3,0,0,0,1,0xff,0}};
        raw.data[13]=dir-1; raw.data[20]=pin|64;
        snapshot.version=snapshot.owned=snapshot.ready=snapshot.valid=1;
        snapshot.generation=snapshot.seq=1;
        snapshot.status_bytes=9; snapshot.ucsi_version=0x120;
        snapshot.updated_ms=1; snapshot.expires_ms=50000;
        snapshot.status[2]=0x3b; snapshot.status[3]=0x40;
        ControllerLoan loan;
        SwitchResult sw{};
        HostPolicy policy{};
        policy.utmiAsPipe=true;
        assert(loan.begin(ms,0,false));
        cc=dir;
        snapshot.connector=2;
        assert(!mixed->start(loan,sw,policy));
        snapshot.connector=1;
        cc=3-dir;
        assert(!mixed->start(loan,sw,policy));
        cc=dir;
        assert(mixed->start(loan,sw,policy) && sw.ok);
        hw.run();
        hw.port=kPortCcs|kPortPed|kPortPp|(5<<10);
        assert(!mixed->drain(true));
        ms+=20;
        assert(!mixed->drain(true) && mixed->usb.progress()==Progress::gen2);
        assert(!gate.retire() && mixed->drain(true));
        assert(!mixed->finish() && !gate.retire());
        hw.halt();
        assert(mixed->finish() && gate.retire() && combo.close() && original==hw.clock);
    }
    puts("PASS production D/F host adapter, both orientations, Gen2, stop-before-restore and USB2 fallback");
}
