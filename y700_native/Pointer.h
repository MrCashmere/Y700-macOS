// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "Router.h"
namespace y7 {
// Use a separate digitizer transducer on the physical SPI pen interface.
// On this composite device IOHIDEventDriver ignored the standalone mouse
// X/Y and attached only its three buttons to the original pen. A logical
// Puck collection keeps Tip, In Range and both absolute axes together.
constexpr uint8_t mouse[]={
    0x05,0x0d,0x09,0x01,0xa1,0x01,0x85,0x02,
    0x09,0x21,0xa1,0x02,0x09,0x42,0x09,0x32,
    0x15,0,0x25,1,0x65,0,0x95,2,0x75,1,0x81,2,0x95,1,0x75,6,0x81,3,
    0x05,1,0x09,0x30,0x09,0x31,0x15,0,0x26,0xff,0x7f,
    0x35,0,0x46,0xff,0x7f,0x65,0,0x75,16,0x95,2,0x81,2,0xc0,0xc0
};
struct Pointer {
    bool pressed;
    Pos point;
    template<class Send> bool report(bool button,Pos p,Send send,bool hover=false) {
        uint8_t bytes[]={2,uint8_t(button?3:hover?2:0),uint8_t(p.x),uint8_t(p.x>>8),uint8_t(p.y),uint8_t(p.y>>8)};
        if(!send(bytes,sizeof(bytes)))return false;
        pressed=button;
        point=button?p:Pos{};
        return true;
    }
    template<class Send> void release(Send send) {
        if(pressed && !report(false,point,send))report(false,point,send);
    }
    template<class Send> void apply(const Batch &b,Send send) {
        if(b.start) {
            release(send);
            if(!pressed && report(false,b.at,send,true) && !report(true,b.at,send))report(false,b.at,send);
        } else if(!b.hold)release(send);
        else if(pressed && (point.x!=b.at.x || point.y!=b.at.y))report(true,b.at,send);
    }
};
} // namespace y7
