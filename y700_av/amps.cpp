// SPDX-License-Identifier: BSD-2-Clause-Patent
// Lenovo TB322FU, secondary MI2S, two AW88461 (chip ID 0x2308).
#include "bus.hpp"
namespace erhai {
namespace {
using namespace y700;
struct Reg { uint16_t addr,value; };
#include "profile.inc"
constexpr uint8_t addr[]={0x34,0x37};
constexpr unsigned mute=0x0100, uls=0x8000, pwd=1, ampPd=2, feedback=0x2000;
constexpr unsigned quiet=0x3ff, limit=11+96;
Bus amp;
bool prepared;
volatile uint32_t *pins[4];
unsigned saved[4],active;
bool read(unsigned n,uint8_t r,unsigned &val){
    uint8_t b[2]={};
    if(amp.master.writeRead(addr[n],&r,1,b,2)!=I2c::ok)return false;
    val=(b[0]<<8)|b[1];
    return true;
}
bool write(unsigned n,uint8_t r,unsigned val){
    uint8_t b[]={r,uint8_t(val>>8),uint8_t(val)};
    for(unsigned i=0;i<3;i++){
        if(amp.master.write(addr[n],b,3)==I2c::ok)return true;
        IODelay(50);
    }
    IOLog("Y700Amp: write failed ch=%u reg=%x\n",n,r);return false;
}
bool change(unsigned n,uint8_t reg,unsigned mask,unsigned val){
    unsigned old=0;
    return read(n,reg,old)&&write(n,reg,(old&~mask)|(val&mask));
}
bool identity(){
    for(unsigned n=0;n<2;n++){
        unsigned id=0;
        if(!read(n,0,id)||id!=0x2308){
            IOLog("Y700Amp: invalid ID addr=%x chip=%04x\n",addr[n],id);return false;
        }
    }
    return true;
}
bool shutdown(){
    bool ok=true;
    for(unsigned n=0;n<2;n++){
        if(!change(n,5,quiet,quiet))ok=false;
        if(!change(n,4,mute|uls|feedback,mute|uls))ok=false;
    }
    IOSleep(1);
    for(unsigned n=0;n<2;n++)
        if(!change(n,4,pwd|ampPd,pwd|ampPd))ok=false;
    return ok;
}
bool configure(){
    for(unsigned n=0;n<2;n++){
        for(auto r:profile[n]){
            // Preserve vendor protection and I2S settings. Start muted and powered down.
            unsigned v=r.value;
            if(r.addr==4)v=(v|pwd|ampPd|mute|uls)&~feedback;
            if(r.addr==5)v|=quiet;
            if(!write(n,r.addr,v))return false;
        }
        unsigned ctl=0,fmt=0;
        if(!read(n,4,ctl)||!read(n,6,fmt)||(ctl&0x8103)!=0x8103||fmt!=profile[n][3].value){
            IOLog("Y700Amp: profile readback ch=%u ctl=%04x i2s=%04x\n",n,ctl,fmt);return false;
        }
    }
    IOLog("Y700Amp: AW88461 stereo IDs 2308/2308, both profiles verified\n");
    return true;
}
bool status(unsigned n,bool running){
    unsigned v=0;
    unsigned need=running?0x211:0x11;
    for(unsigned i=0;i<12;i++){
        IOSleep(2);
        if(!read(n,1,v))break;
        if((v&need)==need){
            if(running)IOLog("Y700Amp: ch=%u SYSST=%04x\n",n,v);
            return true;
        }
    }
    IOLog("Y700Amp: ch=%u SYSST=%04x required=%04x\n",n,v,need);
    return false;
}
bool start(){
    for(unsigned n=0;n<2;n++)if(!change(n,4,pwd,0))return false;
    for(unsigned n=0;n<2;n++)if(!status(n,false))return false;
    for(unsigned n=0;n<2;n++)if(!change(n,4,ampPd,0))return false;
    for(unsigned n=0;n<2;n++)if(!status(n,true))return false;
    for(unsigned n=0;n<2;n++){
        if(!change(n,4,feedback|uls|mute,feedback))return false;
    }
    for(unsigned v=512;;v=v>limit+64?v-64:limit){
        for(unsigned n=0;n<2;n++)if(!change(n,5,quiet,v))return false;
        if(v==limit)break;
        IODelay(180);
    }
    for(unsigned n=0;n<2;n++){
        unsigned ctl=0,vol=0;
        if(!read(n,4,ctl)||!read(n,5,vol)||(ctl&0x8103)||(vol&quiet)!=limit)return false;
    }
    return true;
}
}
// Keep the existing PcmDma ABI. sun_groups[121..124], function 1, 8 mA.
bool tdmPins(bool on){
    if(!on){
        while(active){--active;store(pins[active],saved[active]);}
        return true;
    }
    if(active==4)return true;
    if(!pins[0]){
        auto *p=pin(121),*q=pin(124);
        if(!p||!q)return false;
        pins[0]=p;pins[1]=p+1024;pins[2]=p+2048;pins[3]=q;
    }
    for(unsigned i=0;i<4;i++){
        saved[i]=*pins[i];
        if((saved[i]&0x1800)==0x800){tdmPins(false);return false;}
        unsigned cfg=(saved[i]&~0x3ffu)|0xc4;
        store(pins[i],cfg);++active;
        if(*pins[i]!=cfg){tdmPins(false);return false;}
    }
    IOLog("Y700Amp: MI2S secondary 121-124 active\n");return true;
}
bool ampsProbe(){
    Restore restore{amp};
    prepared=false;
    if(!amp.open(4)||!identity())return false;
    prepared=configure();
    if(!prepared)shutdown();
    return prepared;
}
int ampsOff(void*){
    Restore restore{amp};
    if(!prepared)return 0;
    return amp.open(4)&&identity()&&shutdown()?0:-1;
}
int ampsOn(void*){
    Restore restore{amp};
    if(!prepared||!amp.open(4)||!identity())return -1;
    unsigned fmt=0;
    for(unsigned n=0;n<2;n++){
        if(!read(n,6,fmt))return -1;
        if(fmt!=profile[n][3].value){
            if(!configure()){shutdown();return -1;}
            break;
        }
    }
    if(!start()){shutdown();IOLog("Y700Amp: startup aborted, muted\n");return -1;}
    IOLog("Y700Amp: stereo running, gain code %u\n",limit);return 0;
}
}
