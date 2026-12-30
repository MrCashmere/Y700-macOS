// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Replay selected actual FC report expressions with ordinary IOKit/HID stand-ins.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <array>
#include <cstring>
#include "Buttons.h"
#include "PowerKey.h"
#include "VolumeDirection.h"
#include "VolumeProfile.h"
#include "TouchRotation.h"
using namespace erhaibuttons;
constexpr uint8_t U=kKeyVolumeUp,D=kKeyVolumeDown,P=kKeyPower,B=U|D;
static uint64_t currentAngle=0;
static unsigned propertyReads=0, releases=0;
struct OSObject{virtual ~OSObject()=default;void release(){++releases;}};
struct OSDictionary:OSObject{};
struct OSNumber:OSObject{ uint64_t unsigned64BitValue(){return currentAngle;} };
static OSDictionary dictionary;
static OSNumber number;
struct IOService:OSObject {
    static OSDictionary* serviceMatching(const char *name){if(std::strcmp(name,"ErhaiTouchHID"))std::abort();++propertyReads;return &dictionary;}
    static IOService* copyMatchingService(OSDictionary *);
    OSObject* copyProperty(const char *p){
        if(std::strcmp(p,PAT_PROPERTY))std::abort();
        return currentAngle==UINT64_MAX?static_cast<OSObject*>(&dictionary):static_cast<OSObject*>(&number);
    }
};
static IOService touch;
IOService* IOService::copyMatchingService(OSDictionary*){return currentAngle==720?nullptr:&touch;}
#define OSSafeReleaseNULL(p) do{if(p){p->release();p=nullptr;}}while(0)
#define OSDynamicCast(T,p) dynamic_cast<T*>(p)
/*LOOKUP*/
struct Driver{
    VolumeDirection fVolume;
    PowerKey fPower;
    uint8_t fDown=0,fSent=0,baselineSent=0;
    uint64_t ms=0;
    uint8_t step(uint8_t down,bool ack,bool old=false){
        ms+=100;uint32_t held=0;
        fPower.update(down&P,false,ms,&held);
        uint8_t report;
        if(old)report=/*OLDREPORT*/;
        else{
            const uint8_t mapped=/*MAP*/;
            report=/*NEWREPORT*/;
        }
        fDown=down;
        if(ack)fSent=report;
        return report;
    }
};
// Independent logical oracle: remember each physical label's HID usage,
// a logical release owed before use, and the last acknowledged HID report.
struct Oracle{
    uint8_t mask;
    unsigned target[2]={U,D};
    bool pressed[2]={}, outstanding[2]={}, onWire[2]={};
    uint8_t step(uint8_t down,bool ack,uint64_t angle){
        bool held[2]={bool(down&U),bool(down&D)};
        if(!mask)return down;
        if((held[0]||held[1])&&!(held[0]&&pressed[0])&&!(held[1]&&pressed[1])){
            unsigned i=angle<360&&angle%90==0?unsigned(angle/90):99;
            if(i<4){bool swap=(mask>>i)&1u;target[0]=swap?D:U;target[1]=swap?U:D;}
        }
        bool want[2]={};
        for(unsigned k=0;k<2;++k){
            unsigned slot=target[k]==U?0:1;
            if(held[k]&&!pressed[k]&&onWire[slot])outstanding[slot]=true;
            if(held[k])want[slot]=true;
            pressed[k]=held[k];
        }
        uint8_t output=down&P;
        for(unsigned slot=0;slot<2;++slot){
            if(!onWire[slot])outstanding[slot]=false;
            bool bit=want[slot]&&!outstanding[slot];
            if(ack)onWire[slot]=bit;
            if(bit)output|=slot?D:U;
        }
        return output;
    }
};
uint64_t assertions=0, oldMismatch=0, newMismatch=0, cases=0, unexpectedRead=0, defaultMismatch=0;
#define CHECK(q) do {++assertions;if(!(q)){std::fprintf(stderr,"line %d failed\n",__LINE__);std::abort();}}while(0)
struct Event {uint8_t down; bool ack; uint64_t angle;};
int main(){
    const uint64_t angles[]={0,90,180,270,360,720,UINT64_MAX};
    const uint8_t masks[]={0,3,6,12,9};
    std::array<Event,112> events{};unsigned n=0;
    for(auto angle:angles)for(unsigned down=0;down<8;++down)for(bool ack:{false,true})events[n++]={uint8_t(down),ack,angle};
    for(auto mask:masks)for(const auto &first:events)for(const auto &second:events)for(const auto &third:events){
        Driver now{VolumeDirection{mask},PowerKey{},0,0,0,0},old{VolumeDirection{},PowerKey{},0,0,0,0};
        Oracle want{mask};++cases;
        for(const Event &e:{first,second,third}){
            currentAngle=e.angle;
            unsigned prev=propertyReads,before=releases;
            bool newGroup=(e.down&B)&&!(e.down&B&now.fDown);
            const uint8_t expected=want.step(e.down,e.ack,e.angle);
            const uint8_t actual=now.step(e.down,e.ack);
            if(actual!=expected)++newMismatch;
            ++assertions;
            if(propertyReads-prev!=unsigned(mask!=0&&newGroup))++unexpectedRead;
            ++assertions;
            // On a lookup the match is released even if the service is missing;
            // if it exists, both service and property references are released.
            if(releases-before!=(mask!=0&&newGroup?(e.angle==720?1u:3u):0u))++newMismatch;
            ++assertions;
            if(old.step(e.down,e.ack,true)!=expected){++oldMismatch;if(mask==0)++defaultMismatch;}
        }
    }
    CHECK(newMismatch==0 && unexpectedRead==0 && oldMismatch>0 && defaultMismatch==0);
    // Longer than the exhaustive three-event prefix: dropped HID acknowledgments span up to
    // 11 successive reports, through changes of rotation and through separate physical key presses.
    unsigned long long longEvents=0,longBad=0,longLegacyBad=0;
    for(auto mask:masks)for(unsigned seed=1;seed<=32;++seed){
        Driver cur{VolumeDirection{mask},PowerKey{},0,0,0,0},old{VolumeDirection{},PowerKey{},0,0,0,0};
        Oracle model{mask};uint32_t state=seed;
        for(unsigned j=0;j<128;++j){
            state=state*1664525u+1013904223u;
            const uint8_t down=uint8_t((state>>28)&B)|((j%4==0 && (state&1))?P:0);
            currentAngle=angles[(state>>7)%7];bool ack=(j%12==11)||((j%12<2)&&(state&2));
            const auto expect=model.step(down,ack,currentAngle);++longEvents;
            longBad+=cur.step(down,ack)!=expect;longLegacyBad+=old.step(down,ack,true)!=expect;
        }
    }
    CHECK(longBad==0 && longLegacyBad>0);
    // Explicit 4-step failed-release regression: after rotation the new
    // physical key would reuse the old still-pressed HID usage.
    Driver x{VolumeDirection{9},PowerKey{},0,0,0,0};
    currentAngle=0;CHECK(x.step(U,true)==D);
    currentAngle=90;CHECK(x.step(0,false)==0);
    CHECK(x.step(D,true)==0 && x.fSent==0);
    CHECK(x.step(D,true)==D);
    currentAngle=180;CHECK(x.step(U|D,true)==B);CHECK(x.step(U,true)==U);
    CHECK(x.step(0,true)==0);
    Driver emitted{VolumeDirection{kFcVolumeSwapMask},PowerKey{},0,0,0,0};
    currentAngle=0;CHECK(emitted.step(U,true)==((kFcVolumeSwapMask&1)?D:U));
    currentAngle=270;CHECK(emitted.step(U,true)==((kFcVolumeSwapMask&1)?D:U));
    CHECK(emitted.step(0,true)==0);
    CHECK(emitted.step(U,true)==((kFcVolumeSwapMask&8)?D:U));
    Driver fixed{VolumeDirection{},PowerKey{},0,0,0,0};
    unsigned prev=propertyReads;currentAngle=270;
    CHECK(fixed.step(P|U,true)==(P|U));CHECK(propertyReads==prev);
    currentAngle=360;CHECK(fcPanelRotation()==360);currentAngle=720;CHECK(fcPanelRotation()==UINT64_MAX);
    currentAngle=UINT64_MAX;CHECK(fcPanelRotation()==UINT64_MAX);
    for(unsigned m=0;m<256;++m){
        bool ok=m==0||m==3||m==6||m==12||m==9;
        CHECK(VolumeDirection::validMask(m)==ok);
    }
    std::printf("{\"long_events\":%llu,\"long_candidate_mismatches\":%llu,\"long_legacy_mismatches\":%llu,\"event_sequences\":%llu,\"assertions\":%llu,\"old_mismatches\":%llu,\"new_mismatches\":%llu,\"unexpected_property_queries\":%llu,\"fixed_profile_old_mismatches\":%llu,\"emitted_mask\":%u}\n",
      longEvents,longBad,longLegacyBad,(unsigned long long)cases,(unsigned long long)assertions,(unsigned long long)oldMismatch,(unsigned long long)newMismatch,(unsigned long long)unexpectedRead,(unsigned long long)defaultMismatch,unsigned(kFcVolumeSwapMask));
}
