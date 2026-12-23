// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "Router.h"
namespace y7 {
constexpr unsigned legacy=8;
static unsigned currentMode=legacy;
static unsigned currentTurns=3;
inline bool integrated(uint64_t word){return (word>>53)==(0x5940>>5);}
inline unsigned panelTurns(uint64_t word){return integrated(word)?unsigned(((word>>51)+3)&3):3;}
// The same digitizer may be interpreted in display space or panel space.
// Latch the engine and its orientation on touch-down, including for release.
inline Pos axes(Pos d,unsigned mode,unsigned turns=3) {
    switch(mode&3) {
        case 0:return rotated(d,4-turns); // original panel axes
        case 1:return d;
        case 2:return {d.y,uint16_t(axis-d.x)};
        default:return {uint16_t(axis-d.x),uint16_t(axis-d.y)};
    }
}
template<class Send> struct NativeOutput {
    Send send;
    unsigned mode;
    unsigned turns=3;
    bool operator()(const uint8_t *b,unsigned length)const{
        if(mode==legacy)return send(b,length);
        if(length!=6 || b[0]!=2)return false;
        Pos p=axes({uint16_t(b[2]|(b[3]<<8)),uint16_t(b[4]|(b[5]<<8))},mode,turns);
        uint8_t r[]={2,b[1],uint8_t(p.x),uint8_t(p.x>>8),uint8_t(p.y),uint8_t(p.y>>8)};
        // Apple IOHIDEventService dispatches absolute button changes only
        // in proximity. Emit tip-up BEFORE the out-of-proximity report.
        if(!b[1]) {
            r[1]=2;
            if(!send(r,sizeof r))return false;
            r[1]=0;
        }
        return send(r,sizeof r);
    }
};
template<class T>NativeOutput(T,unsigned)->NativeOutput<T>;
template<class T>NativeOutput(T,unsigned,unsigned)->NativeOutput<T>;
} // namespace y7
