// SPDX-License-Identifier: GPL-2.0-only
// Inject the generated WCD code into a register-backed bus, never MMIO.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include "ErhaiMicBoard.h"
bool plugged;
extern "C" bool y700_external_mic() { return plugged; }
static void IOSleep(unsigned) {}
static void IODelay(unsigned) {}
namespace erhai {
struct SoundWire {
    struct {
        unsigned r[0x2000]{};
        void write(unsigned a,unsigned v) {assert(a<0x2000); r[a]=v;}
        unsigned read(unsigned a){assert(a<0x2000); return r[a];}
    } master;
    uint8_t r[0x3500]{};
    bool update(unsigned a,unsigned m,unsigned v) {assert(a<sizeof r);r[a]=(r[a]&~m)|(v&m); return true;}
    bool write(unsigned a,unsigned v) {return update(a,255,v);}
    bool verify(unsigned a,unsigned m,unsigned v) {assert(a<sizeof r);return (r[a]&m)==v;}
    bool switchBank(unsigned b) {master.write(0x104c,b); return true;}
    bool headphones(bool);
};
#include "RxSdw.inc"
}
#include "WcdTest.inc"
int main() {
    using namespace erhai;
    SoundWire tx,rx;
    assert(prepareWcd(tx));
    for(unsigned i=0;i<4;++i) {
        plugged=i&1;
        assert(rx.headphones(true));
        auto bank=rx.master.read(0x104c);
        assert(rx.master.read(0x1124+bank*64)==0x03000003);
        assert(rx.master.read(0x1224+bank*64)==0x0100003f);
        assert(rx.master.read(0x1324+bank*64)==0x030b0b1f);
        assert(rx.master.read(0x1338+bank*64)==1);
        tx.r[0x3408]=tx.r[0x3409]=7;
        assert(setWcdCapture(tx,true));
        if(plugged) {
            assert(tx.r[0x3022]==20 && tx.r[0x3026]==20 && tx.r[0x3023]==98);
            assert(tx.r[0x3127]==(2<<3));
        } else {
            assert(tx.r[0x3022]==84 && tx.r[0x3026]==84 && tx.r[0x3023]==34);
            assert(tx.r[0x3127]==(1|(4<<3)));
        }
        assert(setWcdCapture(tx,false));
        assert(tx.r[0x3022]==20 && tx.r[0x3026]==20 && tx.r[0x3023]==34);
        assert(tx.r[0x3408]==7 && tx.r[0x3409]==7 && !tx.r[0x3127]);
        assert(rx.headphones(false));
        bank=rx.master.read(0x104c);
        for(unsigned p=1;p<=3;++p) assert(rx.r[p*0x100+bank*16+0x20]==0);
    }
    puts("PASS concurrent SoundWire RX ports, WCD capture bias, ADC2 mux and clock isolation");
}
