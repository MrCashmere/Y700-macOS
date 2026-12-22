// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "bus.hpp"
namespace erhai {
using namespace y700;
static Bus amp;
bool ampsProbe(){
    Restore restore{amp};
    if(!amp.open(4)){IOLog("Y700Amp: GPIO4/5 unavailable\n");return false;}
    for(unsigned n=0;n<2;n++){
        uint8_t r=0,b[2]={};
        unsigned a=n?0x37:0x34;
        I2c result=amp.master.writeRead(a,&r,1,b,2);
        IOLog("Y700Amp: read ID port=%x result=%u chip=%04x\n",a,unsigned(result),b[0]*256+b[1]);
    }
    return false;
}
bool tdmPins(bool on){return !on;}
int ampsOn(void*){return -1;}
int ampsOff(void*){return 0;}
}
