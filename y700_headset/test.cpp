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
struct Dio : Aux {
    bool blockRestore=false, badUsb=false, stuckSbu=false;
    Dio() { r[0]=0xf1; }
    bool write(unsigned reg,uint8_t value) {
        // No reset, audio configuration, jack detection or IRQ clear.
        assert((reg==4 && (value==0x80 || value==0xf8 || value==0x98)) ||
               (reg==5 && (value==0x18 || value==0x78)));
        if (reg==4 && value==0x98) {
            assert(r[4]==0x80 && elapsed-selectedAt>=50);
            if (blockRestore) return false;
        }
        return Aux::write(reg,value);
    }
    bool read(int reg,uint8_t &value) {
        assert(reg==0 || reg==4 || reg==5 || reg==6 || reg==7);
        if (reg==6 && r[4]==0xf8) return false; // AUX doesn't depend on USB
        if (!Aux::read(reg,value)) return false;
        if (r[4]==0x98) {
            if (reg==6 && badUsb) value=0;
            if (reg==7 && stuckSbu) value=0x23;
        }
        return true;
    }
};
static void dioTest() {
    for (unsigned id=0;id<256;++id) {
        Dio dev;
        dev.r[0]=id;
        Route<Dio> route;
        const bool supported=(id&0xf8)==8 || id==0xf1;
        if (supported && id!=0xf1) continue; // tested with the FSA model
        assert(bool(route.apply(dev,1,Dp,nullptr))==supported);
        if (!supported) assert(dev.operations==1 && !dev.writes);
    }
    for (auto mode:{Dp,Flipped}) {
        Dio dev, other;
        Route<Dio> route;
        granted=0;
        assert(!route.apply(dev,1,Analog,commit) && !dev.writes);
        assert(!route.apply(other,2,Analog,commit) && !other.writes);
        granted=6;
        assert(!route.apply(other,2,mode,commit));
        other.r[4]=0xf8; other.r[5]=0x78; other.r[7]=0x1c;
        auto otherOps=other.operations;
        dev.settled=3000;
        assert(route.apply(dev,1,mode,nullptr));
        assert(dev.n==3 && dev.order[0]==0x480 && dev.order[1]==(mode==Dp?0x518:0x578) &&
               dev.order[2]==0x4f8 && dev.elapsed>=dev.settled);
        Route<Dio> inherited;
        assert(inherited.apply(dev,1,mode,nullptr) && dev.n==3);
        assert(!route.apply(dev,1,Analog,commit));
        assert(route.apply(other,2,Usb,nullptr) && other.operations==otherOps);
        for (unsigned id:{0x09,0xf0,0xf2}) {
            dev.r[0]=id;
            assert(!route.apply(dev,1,Usb,nullptr) && dev.n==3);
        }
        dev.r[0]=0xf1;
        assert(route.apply(dev,1,Usb,nullptr) && dev.n==6 && dev.order[3]==0x480 &&
               dev.order[4]==0x518 && dev.order[5]==0x498 && dev.r[6]==5 && !dev.r[7]);
        auto ops=dev.operations;
        assert(route.apply(dev,1,Usb,nullptr) && dev.operations==ops);
    }
    Dio ref;
    Route<Dio> baseline;
    assert(baseline.apply(ref,1,Flipped,nullptr));
    for (unsigned i=0;i<ref.operations;++i) {
        Route<Dio> route;
        Dio dev;
        dev.fail=i;
        assert(!route.apply(dev,1,Flipped,nullptr));
        assert(!route.dirty[0] && dev.r[4]==0x98 && dev.r[5]==0x18 && !dev.r[7]);
    }
    for (unsigned fault=0;fault<3;++fault) {
        Route<Dio> route;
        Dio dev;
        dev.wrong=true;
        dev.blockRestore=fault==0;
        dev.badUsb=fault==1;
        dev.stuckSbu=fault==2;
        assert(!route.apply(dev,1,Flipped,nullptr) && route.dirty[0]);
        assert(dev.elapsed<12000 && !route.apply(dev,1,Dp,nullptr));
        dev.blockRestore=dev.badUsb=dev.stuckSbu=dev.wrong=false;
        assert(route.apply(dev,1,Usb,nullptr) && !route.dirty[0]);
        assert(route.apply(dev,1,Dp,nullptr) && route.apply(dev,1,Usb,nullptr));
    }
    puts("PASS DIO4480 main AUX, ID guard, both polarities, partial I2C failures, USB retry and idle port isolation");
}
// DIO4480 Rev.1.2 pp.13-24 and TB322FC fsa4480-i2c.ko analog_setup.
// Only documented status registers can be read. In particular there are
// no 1Ah/1Bh measurements, and 02h would consume an interrupt.
struct DioAudio {
    uint8_t r[32]{};
    unsigned operations=0, writes=0, resets=0, starts=0, elapsed=0;
    unsigned readyAt=0, offAt=0, swapAt=0;
    int fail=-1, pins=-1, channels=-1;
    unsigned jack=Empty, revoke=0;
    bool timeout=false, noReset=false, stereoFixed=false, unplugOnDrain=false;
    DioAudio(){ reset(); }
    void reset(){
        memset(r,0,sizeof r);
        r[0]=0xf1; r[4]=0x98; r[5]=0x18; r[6]=5;
        r[0x17]=Empty; r[0x1c]=0x20; r[0x1d]=0xff;
        stereoFixed=false;
    }
    bool allowed(unsigned port) const {return granted&(1u<<port);}
    void delay(unsigned us){elapsed+=us;}
    void sleep(unsigned ms){
        elapsed+=ms*1000;
        if(revoke && starts) granted&=~(1u<<revoke);
    }
    bool read(unsigned reg,uint8_t &value) {
        assert(reg==0 || (reg>=4 && reg<=12) || reg==0x12 || reg==0x17);
        if(int(operations++)==fail)return false;
        if((r[0x12]&1) && !timeout && elapsed>=readyAt){
            r[0x12]=0x0c; r[0x17]=jack;
            r[6]=jack==Mic1?0x2a:jack==Mic2?0x1a:jack==Stereo?0xa:5;
            r[7]=jack==Mic1?0x11:jack==Mic2?0x0a:jack==Stereo?2:0;
        }
        if(reg==0x17)assert(!(r[0x12]&1));
        value=r[reg];
        if(reg==0x17 && unplugOnDrain && muted)value=Empty;
        if(r[4]==0x9f && reg==6 && channels>=0)value=channels;
        if(r[4]==0x9f && reg==7 && pins>=0)value=pins;
        return true;
    }
    bool write(unsigned reg,uint8_t value){
        assert(reg==4 || reg==5 || (reg>=8 && reg<=12) ||
               reg==0x12 || reg==0x1c || reg==0x1e);
        if(int(operations++)==fail)return false;
        ++writes;
        if(reg==0x1e){
            assert(value==1);
            if(noReset)return false;
            ++resets;
            reset();
            return true;
        }
        if(reg==0x12){
            assert(value==0x0d && !(r[reg]&1) && resets && r[0x1c]==0);
            for(unsigned i=8;i<=12;++i)assert(r[i]==0x4f);
            assert(r[4]==0x9f && (r[5]==0 || r[5]==7));
            ++starts;
            readyAt=elapsed+10000; // first 5 ms poll must not consume stale 17h
            stereoFixed=false;
        }
        if(reg==4 && value==0x87)offAt=elapsed;
        if(reg==5 && value==7){
            assert(r[4]==0x87 && elapsed-offAt>=1000);
            swapAt=elapsed;
        }
        if(reg==4 && value==0x9f && r[4]==0x87){
            assert(r[5]==7 && elapsed-swapAt>=5000);
            r[6]=0x2a; r[7]=0x11;
            stereoFixed=true;
        }
        if(reg==4 && (value==0x98 || value==0xf8)){
            r[6]=5; r[7]=value==0x98?0:r[5]==0x78?0x1c:0x23;
        }
        r[reg]=value;
        return true;
    }
    bool usb() const {return r[4]==0x98 && r[5]==0x18 && r[6]==5 && !r[7];}
};
static void dioAudioTest(){
    for(unsigned port:{1u,2u}){
        Route<DioAudio> route;
        DioAudio dev, other;
        assert(route.apply(dev,port,Analog,commit) && dev.resets==1 && dev.starts==1);
        assert(route.owner==port && !activePort && !externalMic && !muted);
        assert(!route.apply(other,3-port,Analog,commit) && !other.writes);
        assert(!route.apply(dev,port,Dp,commit));
        assert(route.poll(dev,port,false,commit) && dev.starts==2 && dev.resets==1);
        for(auto jack:{Stereo,Empty,Mic1,Empty,Mic2}){
            dev.jack=jack;
            assert(route.poll(dev,port,false,commit));
            assert(route.owner==port && route.jackState==jack && !muted);
            assert(activePort==(jack==Empty?0:port) && externalMic==hasMic(jack));
            if(jack==Stereo) assert(dev.stereoFixed && !externalMic);
        }
        unsigned writes=dev.writes;
        streamingTest=true;
        assert(route.poll(dev,port,false,commit) && dev.writes==writes);
        dev.jack=dev.r[0x17]=Empty;
        assert(route.poll(dev,port,false,commit) && !activePort && !externalMic);
        dev.jack=Mic2;
        assert(route.poll(dev,port,false,commit) && activePort==port && externalMic);
        streamingTest=false;
        auto before=dev.resets;
        dev.reset();
        assert(route.poll(dev,port,true,commit) && dev.resets==before+1);
        assert(activePort==port && externalMic && !muted);
        dev.jack=Empty;
        assert(route.poll(dev,port,false,commit) && !activePort && !externalMic);
        assert(route.apply(dev,port,Usb,commit) && dev.usb() && !route.owner);
        assert(!route.poll(dev,port,false,commit));
        for(auto jack:{Stereo,Mic1,Mic2}){
            for(int pins=0;pins<64;++pins){
                DioAudio d;
                d.jack=jack; d.pins=pins;
                bool valid=jack==Stereo ? (pins==0x10 || pins==0x11) : pins==(jack==Mic1?0x11:0xa);
                assert(bool(route.apply(d,port,Analog,commit))==valid);
                assert(!muted && externalMic==(valid && hasMic(jack)) && activePort==(valid?port:0));
                assert(route.apply(d,port,Usb,commit) && d.usb());
            }
        }
        for(auto jack:{Stereo,Mic1,Mic2}){
            DioAudio ref;
            ref.jack=jack;
            assert(route.apply(ref,port,Analog,commit));
            const unsigned count=ref.operations;
            assert(route.apply(ref,port,Usb,commit));
            // Fault each I2C transaction, including the return to USB.
            for(unsigned i=0;i<ref.operations;++i){
                DioAudio d;
                d.jack=jack; d.fail=i;
                if(i<count)assert(!route.apply(d,port,Analog,commit));
                else {
                    assert(route.apply(d,port,Analog,commit));
                    assert(!route.apply(d,port,Usb,commit));
                    assert(route.apply(d,port,Usb,commit));
                }
                assert(d.usb() && !route.dirty[port-1] && !route.owner && !activePort && !muted);
            }
        }
        for(unsigned fault=0;fault<8;++fault){
            DioAudio d;
            d.jack=fault==0?3:Mic1;
            if(fault==1)d.channels=5;
            if(fault==2)d.channels=0x1a; // sense line on the wrong return
            if(fault==3)d.timeout=true;
            if(fault==4)d.revoke=port;
            if(fault==5)refuse=true;
            if(fault==6)revokeOnDrain=port;
            if(fault==7)d.unplugOnDrain=true;
            unsigned beforeCommits=externalCommits;
            assert(!route.apply(d,port,Analog,commit));
            assert(!muted && !activePort && !externalMic && !route.owner && d.usb());
            assert(externalCommits==beforeCommits && d.elapsed<500000);
            refuse=false; revokeOnDrain=0; granted=6;
        }
        dev.jack=Mic1;
        assert(route.apply(dev,port,Analog,commit));
        dev.timeout=true;
        assert(!route.poll(dev,port,false,commit) && !muted && !activePort && !externalMic);
        dev.noReset=true;
        assert(!route.apply(dev,port,Usb,commit) && route.dirty[port-1]);
        assert(!route.apply(dev,port,Analog,commit));
        dev.noReset=false;
        // An unexpected ID in a retry must not receive DIO reset writes.
        dev.r[0]=9;
        writes=dev.writes;
        assert(!route.apply(dev,port,Usb,commit) && dev.writes==writes);
        dev.r[0]=0xf1;
        assert(route.apply(dev,port,Usb,commit) && dev.usb() && !route.dirty[port-1]);
        dev.r[4]=0xf8; dev.r[5]=0x78; dev.r[7]=0x1c;
        writes=dev.writes;
        assert(!route.apply(dev,port,Analog,commit) && dev.writes==writes);
    }
    Route<DioAudio> route;
    DioAudio main, sub;
    sub.jack=Mic2;
    assert(route.apply(main,1,Flipped,nullptr));
    assert(!route.apply(main,1,Analog,commit) && !main.resets);
    assert(route.apply(sub,2,Analog,commit) && activePort==2 && externalMic);
    assert(route.apply(sub,2,Usb,commit) && !activePort);
    assert(main.r[7]==0x1c && !main.resets && route.apply(main,1,Usb,nullptr));
    assert(!main.resets && main.usb() && sub.usb());
    resumes=0;
    puts("PASS DIO4480 both audio ports, hotplug, pole validation, resume, I2C faults, USB recovery and AUX isolation");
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
    dioTest();
    dioAudioTest();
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
