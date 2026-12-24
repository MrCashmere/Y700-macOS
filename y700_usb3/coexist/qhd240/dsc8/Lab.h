// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>

// Host-only extensions to the existing DP sink and hardware fixture.
struct Lab {
    uint8_t caps[16]={1,0x21,0,0,8,0,1,0,0,1,2,1,8};
    uint8_t supportsFec=1,fec=0,decoder=0,status=1;
    bool grant=true,advertise=true,timeout=false,lateNack=false,failUndo=false;
    bool busy=false,lowerRate=false,blockSource=false,stale=false;
    unsigned failWord=0,failDce=0,reads=0,writes=0,ppsWrites=0,dceWrites=0,flushes=0;
    unsigned dto=0,count=0;
};
inline Lab lab;
void resetDpu();
void reservePanel();
void verifyDpu(bool compressed);
void blockStop(bool block);
