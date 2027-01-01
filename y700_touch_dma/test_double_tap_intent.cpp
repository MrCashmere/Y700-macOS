// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "DoubleTapIntent.h"
#include <array>
#include <cassert>
#include <cstdio>

using Bytes = std::array<uint8_t, 120>;
using fcgesture::Conditions;
using fcgesture::DoubleTapIntent;
static const Conditions YES{true,true,true,true,true,true,true};

static void seal(Bytes &b) {
    uint8_t sum = 0;
    for (unsigned i=0;i<64;++i) sum=uint8_t(sum+b[i]);
    b[64]=uint8_t(0-sum);
}
static void slot(Bytes &b,unsigned n,unsigned id,unsigned state,unsigned x,unsigned y,bool wide) {
    auto *p=b.data()+6*n;
    p[0]=uint8_t(id*8+state);
    if(wide) {
        x*=10; y*=10;
        p[1]=uint8_t(x>>8); p[2]=uint8_t(x);
        p[3]=uint8_t(y>>8); p[4]=uint8_t(y);
    } else {
        p[1]=uint8_t(x>>4); p[2]=uint8_t(y>>4);
        p[3]=uint8_t((x&15)*16+(y&15));
    }
    seal(b);
}

struct Case {
    DoubleTapIntent recognizer;
    bool wide;
    unsigned n;
    uint64_t base=100, t0=500;
    Conditions eligibility=YES;
    unsigned events=0;
    bool feed(uint64_t offset, const Bytes &b) {
        const bool result=recognizer.observe(base+offset,eligibility,b.data(),n,wide);
        events+=result;
        return result;
    }
    bool nil(uint64_t offset) { return feed(offset, Bytes{}); }
    bool contact(uint64_t offset,unsigned id,unsigned state,unsigned x=700,unsigned y=900) {
        Bytes b{};
        slot(b,4,id,state,x,y,wide);
        return feed(offset,b);
    }
    void setup() {
        assert(!recognizer.observe(base,eligibility));
        assert(!nil(t0-100));
    }
    void first(unsigned dur=60) { assert(!contact(t0,1,1)); assert(!nil(t0+dur)); }
    void second(unsigned start,unsigned dur,unsigned x=700) {
        assert(!contact(start,2,1,x));
        nil(start+dur);
    }
};

int main() {
    unsigned cases=0;
    for(bool wide : {false,true}) for(unsigned n : {65u,120u}) {
        for(unsigned tap : {29u,30u,31u,179u,180u,181u})
            for(unsigned gap : {44u,45u,46u,299u,300u,301u}) {
                Case c{{},wide,n}; c.setup(); c.first(tap);
                c.second(c.t0+tap+gap,60);
                assert(c.events==(tap>=30&&tap<=180&&gap>=45&&gap<=300?1u:0u)); ++cases;
            }
        for(unsigned dist : {0u,159u,160u,161u}) {
            Case c{{},wide,n}; c.setup(); c.first(); c.second(680,60,700+dist);
            assert(c.events==(dist<=160?1u:0u)); ++cases;
        }
        for(unsigned drift : {79u,80u,81u}) {
            Case c{{},wide,n}; c.setup(); c.contact(500,1,1);
            c.contact(550,1,2,700+drift); c.nil(570); c.second(700,70);
            assert(c.events==(drift<=80?1u:0u)); ++cases;
        }
        // DOWN then UP: explicit matching release and a new ID are valid.
        { Case c{{},wide,n}; c.setup(); assert(!c.contact(500,1,1));
          assert(!c.contact(560,1,3)); assert(!c.contact(680,2,1));
          assert(c.contact(740,2,3)); ++cases; }
        // Pending gesture cannot survive any missing qualification or clock rollback.
        for(unsigned index=0;index<8;++index) {
            Case c{{},wide,n}; c.setup(); c.first();
            bool Conditions::*fields[]={&Conditions::optedIn,&Conditions::displayDark,&Conditions::coverOpen,
                &Conditions::systemAwake,&Conditions::interruptReady,&Conditions::controllerReady,&Conditions::penClear};
            if(index<7) {
                c.eligibility.*fields[index]=false;
                assert(!c.recognizer.observe(c.base+580,c.eligibility));
                c.eligibility=YES;
            } else assert(!c.nil(480));
            c.second(700,60); assert(c.events==0); ++cases;
        }
        // Ambiguous reports are not releases. Verify recognition does not
        // carry across checksum loss, watchdog/recovery, out-of-panel,
        // duplicate, multi-finger, reserved, and mismatched UP.
        for(unsigned kind=0;kind<10;++kind) {
            Case c{{},wide,n}; c.setup(); c.contact(500,1,1);
            Bytes b{};
            switch(kind) {
            case 0: b[64]=1; break;
            case 1: for(unsigned i=0;i<6;++i) b[i]=0xfd; seal(b); break;
            case 2: for(unsigned i=0;i<6;++i) b[i]=0x77; seal(b); break;
            case 3: slot(b,0,1,2,Y7_PANEL_W,0,wide); break;
            case 4: slot(b,1,1,2,0,Y7_PANEL_H,wide); break;
            case 5: slot(b,0,1,3,0,0,wide); slot(b,1,1,2,700,900,wide); break;
            case 6: slot(b,0,1,2,700,900,wide); slot(b,2,2,1,800,900,wide); break;
            case 7: slot(b,7,1,4,700,900,wide); break;
            case 8: slot(b,5,11,1,700,900,wide); break;
            case 9: slot(b,5,2,3,0,0,wide); break;
            }
            assert(!c.feed(560,b)); c.nil(590); c.second(700,60);
            assert(c.events==0); ++cases;
        }
        // Ignore an isolated MOVE, zero length or incomplete touch prefix.
        { Case c{{},wide,n};c.setup(); c.contact(500,1,2); c.nil(560);
          c.second(680,60); assert(c.events==0); ++cases; }
        { Case c{{},wide,n};c.setup(); c.first();Bytes b{};
          assert(!c.recognizer.observe(c.base+580,YES,b.data(),64,wide));
          c.second(680,60); assert(c.events==0); ++cases; }
        // Start-up must observe a neutral frame; do not carry a held finger.
        { Case c{{},wide,n}; assert(!c.recognizer.observe(c.base,YES));
          c.contact(500,1,1); c.nil(560); c.second(680,60);
          assert(c.events==0); ++cases; }
        // Cooling inhibits subsequent candidates, then recovers.
        { Case c{{},wide,n};c.setup();c.first();c.second(680,60);
          c.nil(900); c.contact(1000,1,1); c.nil(1060); c.second(1200,60);
          assert(c.events==1); c.nil(1800); c.contact(1900,1,1);c.nil(1960);
          c.second(2100,60); assert(c.events==2); ++cases; }
        // Default is disabled, regardless of reports.
        { Case c{{},wide,n};c.eligibility=Conditions{};c.setup();c.first();c.second(680,60);
          assert(c.events==0); ++cases; }
    }
    printf("PASS %u FC double-tap intent scenarios (synthetic; no device/HID/power operation)\n",cases);
}
