// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "TouchMap.h"
namespace y7 {
struct Finger { uint8_t id, palm; int32_t x, y; };
static_assert(sizeof(Finger)==12 && __builtin_offsetof(Finger,x)==4);
inline Pos raw(Finger p) {
    return {uint16_t(unsigned(p.x)*axis/maxX), uint16_t(unsigned(p.y)*axis/maxY)};
}
inline Pos landscape(Pos p) {return rotated(p,3);}
inline bool inside(Y7Rect r,Pos p) {
    unsigned x=p.x*Y7_W, y=p.y*Y7_H;
    return x>=r.left*axis && x<r.right*axis && y>=r.top*axis && y<r.bottom*axis;
}
inline bool intercept(Y7Rect r,Finger f) {
    if(!y7valid(r) || f.palm || unsigned(f.x)>maxX || unsigned(f.y)>maxY)return false;
    const Pos p=raw(f);
    // R3.3 suppresses both the visible panel and the pre-rotation
    // Assistive Control region. Both send the same landscape coordinates.
    return inside(r,landscape(p)) || inside(r,p);
}
inline bool fresh(uint64_t now, uint64_t updated) {
    return updated && now>=updated && now-updated<Y7_TTL_NS;
}
struct Batch {
    Finger direct[10];
    unsigned size,cancelDirect;
    bool start,hold,end;
    Pos at;
};
struct Router {
    unsigned seen, converted, blocked;
    uint64_t lastView;
    uint8_t owner;
    Pos last;
    // Track by hardware contact ID, not by report order. Never fabricate
    // a fresh direct-touch down in the middle of a converted gesture.
    Batch route(const Finger *p,unsigned n,Y7Rect r,uint64_t view=0) {
        Batch b{};
        if(view)r={}; // mirror contacts always use the direct path
        const auto margins=Insets::decode(view);
        const bool desktopAxes=directMode(view)!=0;
        const unsigned spin=directTurns(view);
        // A display change must not turn an existing drag into a new tap.
        if(lastView!=view) {
            b.cancelDirect=seen & ~(converted|blocked);
            blocked|=seen;
        }
        lastView=view;
        unsigned present=0;
        for(unsigned i=0;i<n && i<10;i++)
            if(p[i].id && p[i].id<=10)present|=1u<<p[i].id;
        if(owner && !(present & ~blocked & (1u<<owner))) {
            b.end=true;owner=0;last={};
        }
        unsigned mask=0;
        uint8_t first=0;
        for(unsigned i=0;i<n && i<10;i++) {
            Finger f=p[i];
            if(!f.id || f.id>10)continue;
            const unsigned bit=1u<<f.id;
            if(mask&bit)continue;
            mask|=bit;
            if(blocked&bit)continue;
            if((desktopAxes && (unsigned(f.x)>maxX || unsigned(f.y)>maxY)) ||
               !margins.remap(f.x,f.y,seen&bit)){
                blocked|=bit;
                continue;
            }
            if(!(seen&bit) && intercept(r,f)){
                converted|=bit;
                if(!first && !owner)first=f.id;
            }
            if(!(converted&bit)) {
                // Nt36536 normalizes X and Y independently. Rotate in HID
                // space, then express the result in its original SPI ranges.
                if(spin) {
                    const Pos d=rotated(raw(f),spin);
                    f.x=int32_t((d.x*maxX+axis/2)/axis);
                    f.y=int32_t((d.y*maxY+axis/2)/axis);
                }
                b.direct[b.size++]=f;
                continue;
            }
            if(!f.palm && (f.id==first || f.id==owner) && y7valid(r)
                && unsigned(f.x)<=maxX && unsigned(f.y)<=maxY) {
                b.at=landscape(raw(f));
                b.hold=true;
            }
        }
        if(b.hold) {
            if(!owner){owner=first;b.start=true;}
            last=b.at;
        } else if(owner) {
            b.end=true;b.at=last;owner=0;last={};
        }
        seen=mask;
        converted&=mask;
        blocked&=mask;
        return b;
    }
};
} // namespace y7
