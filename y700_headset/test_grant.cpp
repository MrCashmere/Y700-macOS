// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Exercise the actual grant snapshots and SE5 lock. Only the bus, UCSI
// notifications, clock and downstream audio callback are simulated.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#define Y700_SE5_MODEL
#include "../y700_dual/Se5.h"
#include "Route.h"

unsigned y700_se5_active;
namespace {
unsigned port, published, commits;
bool paused;
enum Stage { Idle, Detecting, Draining };
Stage interruptAt;
unsigned interruptedPort;
struct Switch {
    uint8_t reg[32]{};
    void reset() {
        memset(reg,0,sizeof reg);
        reg[0]=0xf1;
        reg[4]=0x98; reg[5]=0x18; reg[6]=5;
    }
    bool usb() const {
        return reg[4]==0x98 && reg[5]==0x18 && reg[6]==5 && !reg[7] && !reg[0x12];
    }
} chip[2];
void checkUnlocked() {
    // Another SE5 client can take the bus during every delay or callback.
    y700::Se5Guard other(0);
    assert(other.held);
}
}
namespace y700 {
struct Se5Device {
    uint8_t address=0,failedReg=0;
    const char *fault=nullptr;
    Switch &target(const Se5Guard &guard,uint8_t reg) {
        assert(guard.held && address==0x44-port && reg<32);
        Se5Guard competing(0);
        assert(!competing.held);
        return chip[port-1];
    }
    bool readReg(const Se5Guard &guard,uint8_t reg,uint8_t &value) {
        value=target(guard,reg).reg[reg];
        return true;
    }
    bool writeReg(const Se5Guard &guard,uint8_t reg,uint8_t value) {
        auto &s=target(guard,reg);
        if (reg==0x1e && value==1) s.reset();
        else s.reg[reg]=value;
        return true;
    }
};
}
void IODelay(unsigned) { checkUnlocked(); }
void IOLog(const char *,...) {}
#include "Accessory.cpp"

static void replug(unsigned p) {
    const unsigned bit=1u<<p;
    const unsigned before=y700_audio_mask;
    assert(before&bit);
    __atomic_fetch_and(&y700_audio_mask,~bit,__ATOMIC_RELEASE);
    __atomic_add_fetch(&y700_audio_epoch[p-1],1u,__ATOMIC_RELEASE);
    __atomic_fetch_or(&y700_audio_mask,bit,__ATOMIC_RELEASE);
    assert(y700_audio_mask==before);
}
static void interrupt(Stage at) {
    if (interruptAt!=at) return;
    interruptAt=Idle;
    replug(interruptedPort);
}
void IOSleep(unsigned) {
    checkUnlocked();
    auto *r=chip[port-1].reg;
    if (r[0x12]==0x0d) {
        interrupt(Detecting);
        r[0x12]=0x0c; r[0x17]=y700audio::Mic1;
        r[6]=0x2a; r[7]=0x11;
    }
}
static int notify(unsigned pause,unsigned p,unsigned jack) {
    checkUnlocked();
    if (pause) {
        assert(!paused);
        paused=true;
        interrupt(Draining);
    } else {
        assert(paused);
        paused=false;
        published=p;
        if (p) {
            assert(p==port && jack==y700audio::Mic1);
            ++commits;
        }
    }
    return 1;
}
int main() {
    using namespace y700audio;
    y700_audio_register(notify);
    y700_audio_mask=6;
    for (auto &s:chip) s.reset();
    for (port=1;port<=2;++port) {
        for (Stage stage:{Detecting,Draining}) {
            const unsigned before=commits;
            interruptedPort=port;
            interruptAt=stage;
            assert(!y700_accessory_switch(port,Analog));
            assert(interruptAt==Idle && !paused && !published && commits==before);
            assert(chip[0].usb() && chip[1].usb());

            // A fresh attempt may acquire the replacement. Events on the
            // other connector must not invalidate this grant.
            interruptedPort=3-port;
            interruptAt=stage;
            assert(y700_accessory_switch(port,Analog));
            assert(interruptAt==Idle && published==port && commits==before+1);
            replug(3-port);
            assert(y700_accessory_poll(port,0) && published==port);
            replug(port);
            assert(!y700_accessory_poll(port,0));
            assert(!y700_accessory_switch(port,Analog));
            assert(y700_accessory_switch(port,Usb));
            assert(!paused && !published && chip[0].usb() && chip[1].usb());
            checkUnlocked();
        }
    }
    puts("PASS Accessory grant ABA during detection, DSP drain and ownership, cross-port isolation and SE5 lock lifetime");
}
