// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "bus.hpp"
using namespace y700;
namespace {
Bus bus;
struct State { unsigned code; uint8_t control,sinks; };
static_assert(sizeof(State)==8);
constexpr uint8_t address=0x76;
bool readReg(uint8_t r,uint8_t &v){
    return bus.master.writeRead(address,&r,1,&v,1)==I2c::ok;
}
bool writeReg(uint8_t r,uint8_t v){
    const uint8_t data[]={r,v};
    return bus.master.write(address,data,2)==I2c::ok;
}
bool brightness(unsigned &v){
    uint8_t hi=0,lo=0;
    if(!readReg(4,hi)||!readReg(5,lo))return false;
    v=((hi&15u)<<8)|lo; return true;
}
void record(State *s,unsigned code){
    s[0]={code,uint8_t(code!=0),uint8_t(code?0x41:0)};
    s[1]={};
}
unsigned raw(unsigned code){
    if(!code)return 0;
    unsigned value=(code*4095u+1023)/2047u;
    return value<10?10:value;
}
}
// vendor_boot_a msm_drm.ko bl_data[0] and aw99706a_match_table.
// Retain the lamp setup done by the bootloader, no bias, HBM or reset writes.
extern "C" bool y700_bl_probe(void*,unsigned,State *s){
    Restore done{bus};
    if(!bus.open(8)){IOLog("Y700BL: SDA/SCL unavailable\n");return false;}
    uint8_t id=0;
    unsigned b=0;
    bool ok=readReg(0x11,id)&&id==7&&brightness(b);
    IOLog("Y700BL: AW99706A at 76 id=%x level=%u valid=%u\n",id,b,ok);
    if(!ok||!b)return false;
    record(s,(b*2047u+2047)/4095);
    return true;
}
extern "C" bool y700_bl_boot(void*,void*,unsigned code,bool on,State *s){
    record(s,on?code:0);return on;
}
extern "C" bool y700_bl_apply(State *s,unsigned code,bool on){
    Restore done{bus};record(s,0);
    if(code>2047 || !bus.open(8))return false;
    const unsigned value=on?raw(code):0;
    unsigned before=0,after=0;
    if(!brightness(before))return false;
    if(before!=value && (!writeReg(4,value>>8)||!writeReg(5,value&255)||
            !brightness(after)||value!=after)){
        writeReg(4,before>>8);writeReg(5,before&255);
        IOLog("Y700BL: readback failed old=%u requested=%u read=%u\n",before,value,after);
        return false;
    }
    record(s,on?code:0);
    static unsigned changes;
    if(before!=value && ((++changes<=6)||!(changes%64)))
        IOLog("Y700BL: level=%u verified=%u\n",code,value);
    return true;
}
