// SPDX-License-Identifier: BSD-2-Clause-Patent
// Run the actual Bus and Restore on RAM-backed GPIOs and synthetic transfers.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include "Sm8750BitI2c.h"
namespace y700 {
static unsigned writes, opens, closes;
static unsigned regs[2][256];
static int missing=-1, failWrite=-1;
static uint32_t lines[4*1024];
static uint32_t busPins[2*1024];
static volatile uint32_t *pin(unsigned n) {
    if (n==4) return busPins;
    assert(n==121 || n==124);
    return lines+1024*(n-121);
}
static void store(volatile uint32_t *p,uint32_t v) {
    // GPIO_IN_OUT bit 0 is a read-only input. Count the actual SDA latch
    // writes in Wire::start/end, including restoration on every early exit.
    if (p==busPins+1 || p==busPins+1025) {
        if (p==busPins+1) {
            assert(v==0 || v==2);
            if (v==0) { assert(opens==closes); ++opens; }
            else { assert(opens==closes+1); ++closes; }
        }
        v|=*p&1;
    }
    *p=v;
}
static void IOLog(const char *,...) {}
static void IOSleep(unsigned) {}
static void IODelay(unsigned) {}
struct BitI2c {
    enum { ok, failed };
    void configure(sm8750i2c::LineIo, unsigned, unsigned) {}
    int channel(uint8_t addr) {
        assert(opens==closes+1);
        assert(addr==0x34 || addr==0x37);
        return addr==0x34 ? 0 : 1;
    }
    int writeRead(uint8_t a,uint8_t *r,unsigned n,uint8_t *out,unsigned m) {
        assert(n==1 && m==2);
        int ch=channel(a);
        if (ch==missing) return failed;
        const auto v=regs[ch][*r];
        out[0]=uint8_t(v>>8); out[1]=uint8_t(v);
        return ok;
    }
    int write(uint8_t a,const uint8_t *v,unsigned n) {
        assert(n==3);
        ++writes;
        const auto ch=channel(a);
        if (ch==failWrite) return failed;
        regs[ch][v[0]]=unsigned(v[1])<<8 | v[2];
        return ok;
    }
};
using I2c=BitI2c;
#include "Bus.inc"
}
#include "Stereo.inc"

int main() {
    using namespace y700;
    regs[0][0]=regs[1][0]=0x2308;
    busPins[0]=0x44; busPins[1024]=0x84;
    busPins[1]=3; busPins[1025]=2; // SCL low, acquisition must fail.
    assert(!erhai::ampsProbe() && erhai::ampsOn(nullptr)<0 && !erhai::ampsOff(nullptr));
    assert(!opens && !closes && !writes && !erhai::amp.busy);
    busPins[1025]=3;
    for (int ch : {0,1}) {
        regs[ch][0]=0x2307;
        assert(!erhai::ampsProbe() && !writes);
        regs[ch][0]=0x2308;
        missing=ch;
        assert(!erhai::ampsProbe() && !writes);
        missing=-1;
    }
    for (int ch : {0,1}) {
        failWrite=ch;
        assert(!erhai::ampsProbe());
        const auto before=opens;
        assert(erhai::ampsOn(nullptr)<0 && !erhai::ampsOff(nullptr));
        assert(before==opens && opens==closes && !erhai::amp.busy);
        failWrite=-1;
        assert(erhai::ampsProbe());
        busPins[1]=2;
        assert(erhai::ampsOn(nullptr)<0 && erhai::ampsOff(nullptr)<0);
        assert(opens==before+1 && closes==opens && !erhai::amp.busy);
        busPins[1]=3;
        regs[0][1]=regs[1][1]=0x211;
        regs[ch][1]=0x11;
        assert(erhai::ampsOn(nullptr)<0);
        for (const auto &r:regs) assert((r[4]&0xa103)==0x8103 && (r[5]&1023)==1023);
        regs[ch][1]=0x211;
        assert(!erhai::ampsOn(nullptr));
        for (const auto &r:regs) assert((r[4]&0xa103)==0x2000 && (r[5]&1023)==107);
        assert(!erhai::ampsOff(nullptr));
        assert(busPins[0]==0x44 && busPins[1024]==0x84 && busPins[1]==3 && busPins[1025]==3);
        assert(!erhai::amp.busy && opens==before+4 && opens==closes);
        for (const auto &r:regs) assert((r[4]&0xa103)==0x8103 && (r[5]&1023)==1023);
    }
    assert(opens==closes);
    puts("PASS two AW88461 IDs, unavailable channel, profile failure, mute on failed start and stereo shutdown");
}
