// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "Panel.h"

namespace y7 {
constexpr unsigned maxX=Y7_PANEL_W-1, maxY=Y7_PANEL_H-1, axis=32767;
struct Pos { uint16_t x, y; };

inline Pos rotated(Pos p,unsigned turns) {
    switch(turns&3) {
        case 0:return p;
        case 1:return {uint16_t(axis-p.y),p.x};
        case 2:return {uint16_t(axis-p.x),uint16_t(axis-p.y)};
        default:return {p.y,uint16_t(axis-p.x)};
    }
}
inline bool viewTag(uint64_t word) {
    const unsigned tag=unsigned(word>>48);
    return tag>=0x5960 && tag<=0x596b;
}
// Bits 48..49 carry the built-in orientation even when the keyboard is off.
// 0: WindowServer rotates. 1: direct reports use desktop axes. 2: reverse.
inline unsigned directMode(uint64_t view) {
    return viewTag(view)?unsigned(view>>50)&3u:0;
}
inline unsigned directTurns(uint64_t view) {
    const unsigned t=unsigned(view>>48)&3u;
    switch(directMode(view)) {
        case 1:return t;
        case 2:return (4-t)&3u;
        default:return 0;
    }
}
inline bool validView(uint64_t word) {
    if(!viewTag(word))return false;
    if(word==Y7_VIEW_CLEAR)return true;
    const bool sideways=(word>>48)&1;
    const unsigned w=sideways?Y7_PANEL_H:Y7_PANEL_W;
    const unsigned h=sideways?Y7_PANEL_W:Y7_PANEL_H;
    const Y7Rect r=y7unpack(word);
    const bool full=directMode(word) && !r.left && !r.top;
    return (full || (bool(r.left)!=bool(r.top))) && r.left+r.right==w && r.top+r.bottom==h &&
           r.left+w/4<=r.right && r.top+h/4<=r.bottom;
}

// Undo symmetric margins in the SPI coordinate system before either route.
struct Insets {
    unsigned x,y;
    static Insets decode(uint64_t view) {
        const Y7Rect r=y7unpack(view);
        return (view>>48)&1 ? Insets{r.top,r.left} : Insets{r.left,r.top};
    }
    static int stretch(unsigned value,unsigned inset,unsigned last) {
        if(value<=inset)return 0;
        if(value>=last-inset)return int(last);
        const unsigned span=last-2*inset;
        return int(((value-inset)*last+span/2)/span);
    }
    bool remap(int32_t &px,int32_t &py,bool held) const {
        if(!x && !y)return true;
        if(unsigned(px)>maxX || unsigned(py)>maxY)return false;
        if(!held && (unsigned(px)<x || unsigned(px)>maxX-x ||
                     unsigned(py)<y || unsigned(py)>maxY-y))return false;
        px=stretch(px,x,maxX);
        py=stretch(py,y,maxY);
        return true;
    }
};
} // namespace y7
