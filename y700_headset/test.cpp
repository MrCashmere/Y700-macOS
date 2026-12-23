// SPDX-License-Identifier: GPL-2.0-only
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "Route.h"
#include "Codec.h"
#include "ErhaiMicBoard.h"
using namespace y700audio;
static bool externalMic;
extern "C" bool y700_external_mic(){return externalMic;}
static unsigned activePort;
static bool muted, refuse, streamingTest;
static unsigned resumes, granted=6, revokeOnDrain;
static unsigned externalCommits;
int commit(unsigned pause,unsigned port,unsigned jack) {
    if(pause==2 && streamingTest) return 2;
    if(pause==3) ++resumes;
    if(pause && revokeOnDrain) granted&=~(1u<<revokeOnDrain);
    if(!pause && port) ++externalCommits;
    if(pause) { assert(!muted); if(refuse) return 0; muted=true; }
    else { assert(muted); muted=false; activePort=port; externalMic=hasMic(jack); }
    return 1;
}
struct Fsa {
    uint8_t r[32]={9};
    int fail=-1, pinOverride=-1;
    unsigned operations=0,writes=0;
    uint8_t jack=4;
    bool timeout=false;
    unsigned *grant=&granted;
    unsigned revokeDuringSleep=0;
    bool allowed(unsigned port) const {return (*grant&(1u<<port))!=0;}
    bool read(int reg,uint8_t &v) {
        if((int)operations++==fail) return false;
        v=r[reg]; return true;
    }
    bool write(unsigned reg,uint8_t v) {
        if((int)operations++==fail) return false;
        ++writes; r[reg]=v;
        if(reg==4) {
            r[6]=(r[5]&24)?5:10;
            r[7]=(v&96)?(r[5]==0x78?0x1c:0x23):0;
        }
        if(reg==0x12 && !timeout) {
            r[reg]=0; r[0x17]=jack; r[7]=pinOverride>=0?pinOverride:jack==2?0x02:jack==4?0x11:0xa;
        }
        return true;
    }
    void delay(unsigned){}
    void sleep(unsigned){if(revokeDuringSleep)*grant&=~(1u<<revokeDuringSleep);}
};
struct Aux : Fsa {
    unsigned elapsed=0, selectedAt=0, settled=0;
    bool wrong=false, ignore=false, usbReady=false;
    unsigned order[24]{}, n=0;
    Aux() { r[4]=0x98; r[5]=0x18; r[6]=5; }
    void delay(unsigned us){ elapsed+=us; }
    void sleep(unsigned ms){ elapsed+=ms*1000; }
    bool write(unsigned reg,uint8_t value) {
        assert(n<24);
        order[n++]=(reg<<8)|value;
        if (reg==5) selectedAt=elapsed;
        if (reg==4 && value==0xf8) {
            assert(r[4]==0x80 && elapsed-selectedAt>=50);
            if (ignore) return true;
        }
        return Fsa::write(reg,value);
    }
    bool read(int reg,uint8_t &value) {
        if (!Fsa::read(reg,value)) return false;
        if (r[4]==0xf8) {
            if (reg==6 && !usbReady) value=0;
            if (reg==7 && elapsed<settled) value=0;
            else if (reg==7 && wrong) value=0x23;
        }
        return true;
    }
};
static void auxTest() {
    for (auto mode:{Dp,Flipped}) {
        Route<Aux> route;
        Aux dev;
        dev.settled=3000;
        assert(route.apply(dev,1,mode,nullptr));
        assert(dev.n==3 && dev.order[0]==0x480 && dev.order[1]==(mode==Dp?0x518:0x578) &&
               dev.order[2]==0x4f8 && dev.elapsed>=dev.settled);
        // Firmware already configured the requested orientation.
        Route<Aux> inherited;
        assert(inherited.apply(dev,1,mode,nullptr) && dev.n==3);
        assert(route.apply(dev,1,Usb,nullptr) && dev.r[4]==0x98 && !dev.r[7]);
    }
    for (unsigned fault=0;fault<4;++fault) {
        Route<Aux> route;
        Aux dev;
        dev.wrong=fault==0;
        dev.ignore=fault==1;
        if (fault==2) dev.settled=20000;
        if (fault==3) dev.r[0]=0x77;
        assert(!route.apply(dev,1,Flipped,nullptr));
        assert(dev.r[4]==0x98 && !dev.r[7] && dev.elapsed<10000);
        if (fault==3) assert(!dev.writes);
    }
    puts("PASS both AUX polarities, break/select/settle, independent USB, bounded timeout and rollback");
}
struct Bus {
    unsigned r[0x3500]{};
    unsigned n=0;
    int fail=-1;
    bool update(unsigned reg,unsigned mask,unsigned v) {
        assert(reg<0x3500); if((int)n++==fail) return false;
        r[reg]=(r[reg]&~mask)|(v&mask);
        return true;
    }
    bool verify(unsigned reg,unsigned mask,unsigned value) {
        return (r[reg]&mask)==(value&mask);
    }
    unsigned read(unsigned reg) {assert(reg<0x1000);return r[reg];}
    void write(unsigned reg,unsigned v) {assert(reg<0x1000);r[reg]=v;}
};
int main(){
    auxTest();
    Route<Fsa> route;
    Fsa a,b;
    assert(!route.apply(a,0,1,commit) && !route.apply(a,2,Dp,commit) && !a.operations);
    assert(route.apply(a,1,Dp,commit) && a.r[7]==0x23);
    assert(!route.apply(a,1,Analog,commit));
    assert(route.apply(b,2,Analog,commit) && externalMic && activePort==2);
    assert(!route.apply(a,1,Analog,commit) && a.r[7]==0x23);
    assert(route.apply(a,1,Usb,commit) && activePort==2);
    assert(!route.apply(a,1,Analog,commit));
    assert(route.apply(a,1,Flipped,commit) && a.r[7]==0x1c);
    assert(route.apply(b,2,Usb,commit) && !activePort);
    assert(route.apply(a,1,Usb,commit));
    for(unsigned j=0;j<16;++j) {
        a.jack=j;
        assert(route.apply(a,1,Analog,commit)==(j==1 || j==2 || j==4 || j==8));
        assert(!muted && externalMic==hasMic(j));
        if(externalMic) {
            auto x=erhai::micboard::paths.begin();
            assert(x->amic==2 && x->adc==2 && x->dec==0 && x->bias==2);
            assert(erhai::micboard::swrInput(x->adc)==5);
        }
        assert(route.apply(a,1,Usb,commit));
        auto p=erhai::micboard::paths.begin();
        assert(p[0].amic==1 && p[1].amic==4 && p[1].adc==2 && p[1].bias==4);
    }
    a.timeout=true;
    assert(!route.apply(a,1,Analog,commit) && a.r[4]==0x98 && !activePort && !muted);
    a.timeout=false; a.r[0x12]=0; a.jack=4; refuse=true;
    assert(!route.apply(a,1,Analog,commit) && !muted);
    refuse=false;
    Fsa x;
    assert(route.apply(x,1,Analog,commit));
    auto ops=x.operations;
    assert(route.apply(x,1,Usb,commit));
    for(unsigned i=0;i<ops;++i) {
        Fsa y; y.fail=i;
        assert(!route.apply(y,1,Analog,commit) && !muted && !activePort);
    }
    Fsa stereo;
    stereo.jack=2;
    for(int pins=0; pins<64; ++pins) {
        stereo.pinOverride=pins;
        const bool grounded=pins==2 || pins==16;
        assert(route.apply(stereo,1,Analog,commit)==grounded);
        assert(!externalMic && activePort==unsigned(grounded));
        assert(route.apply(stereo,1,Usb,commit));
    }
    puts("PASS three-pole ground and disconnected mic verified for all 64 SBU states");
    Fsa stale;
    auto previous=externalCommits;
    granted=0;
    assert(!route.apply(stale,1,Analog,commit) && !stale.operations);
    granted=6;
    stale.r[4]=0xf8; stale.r[5]=0x78;
    assert(!route.apply(stale,1,Analog,commit) && !stale.writes);
    stale.r[4]=0x98; stale.r[5]=0x18;
    stale.revokeDuringSleep=1;
    assert(!route.apply(stale,1,Analog,commit) && stale.r[4]==0x98 && !activePort);
    stale.revokeDuringSleep=0;
    granted=6; revokeOnDrain=1;
    assert(!route.apply(stale,1,Analog,commit) && !muted && stale.r[4]==0x98);
    assert(externalCommits==previous);
    granted=6; revokeOnDrain=0;
    assert(route.apply(stale,1,Analog,commit));
    revokeOnDrain=1;
    auto beforeWrites=stale.writes;
    assert(!route.poll(stale,1,true,commit) && !muted && !activePort);
    assert(stale.writes==beforeWrites && route.apply(stale,1,Usb,commit));
    granted=6; revokeOnDrain=resumes=0;
    assert(route.apply(stale,1,Analog,commit));
    stale.r[4]=0xf8; stale.r[5]=0x78;
    beforeWrites=stale.writes;
    assert(!route.poll(stale,1,false,commit) && route.apply(stale,1,Usb,commit));
    assert(!activePort && !muted && stale.writes==beforeWrites);
    puts("PASS stale accessory cancellation during detect, DSP drain and wake, inherited AUX preserved");
    Fsa adapter;
    adapter.jack=1;
    adapter.r[0x1d]=255; adapter.r[0x12]=12;
    assert(route.apply(adapter,2,Analog,commit) && route.owner==2 && !activePort);
    assert(route.poll(adapter,2,false,commit) && !activePort && !muted);
    adapter.jack=8;
    assert(route.poll(adapter,2,false,commit) && activePort==2 && externalMic);
    auto written=adapter.writes;
    streamingTest=true;
    assert(route.poll(adapter,2,false,commit) && adapter.writes==written);
    adapter.r[0]=0;
    assert(route.poll(adapter,2,true,commit) && adapter.writes==written && !resumes);
    adapter.r[0]=9; adapter.r[4]=0; adapter.r[5]=0x18;
    assert(route.poll(adapter,2,false,commit) && adapter.r[4]==0x99 && resumes==1);
    assert(activePort==2 && externalMic && !muted);
    adapter.jack=adapter.r[0x17]=1;
    assert(route.poll(adapter,2,false,commit) && !activePort && !externalMic);
    adapter.jack=2;
    assert(route.poll(adapter,2,false,commit) && activePort==2 && !externalMic);
    streamingTest=false;
    adapter.r[0x1a]=adapter.r[0x1b]=255;
    assert(route.poll(adapter,2,false,commit) && !activePort && route.owner==2);
    adapter.r[0x1a]=adapter.r[0x1b]=3;
    assert(route.poll(adapter,2,false,commit) && activePort==2 && !externalMic);
    adapter.timeout=true;
    assert(!route.poll(adapter,2,false,commit) && !activePort && !muted);
    assert(route.apply(adapter,2,Usb,commit));
    assert(!route.poll(adapter,2,false,commit));
    puts("PASS empty adapter, idle reprobe, passive stream monitoring and resume retry");
    auto wait=[](unsigned){};
    for(unsigned i=0;i<=sizeof(enableHP)/sizeof(Step);++i) {
        Bus bus;
        bus.fail=i;
        assert(codec(bus,true,wait)==(i==sizeof(enableHP)/sizeof(Step)));
        bus.fail=-1;
        assert(codec(bus,false,wait));
        assert(!bus.r[0x3009] && !bus.r[0x3008]);
        assert(rxPath(bus,true) && bus.r[0x400]==0x34 && bus.r[0x4c0]==0x34);
        assert(rxPath(bus,false) && !(bus.r[0x400]&0x20) && !bus.r[0x200]);
    }
    puts("PASS FSA4480 two ports, AUX polarity, jack classification, I2C faults, WCD unwind and AMIC restore");
    return 0;
}
