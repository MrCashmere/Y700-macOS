// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "Panel.h"
namespace y7 {
struct Finger { uint8_t id, palm; int32_t x, y; };
static_assert(sizeof(Finger)==12 && __builtin_offsetof(Finger,x)==4);
constexpr unsigned maxX=1903, maxY=3039, axis=32767;
struct Pos { uint16_t x, y; };
inline Pos raw(Finger p) {
    return {uint16_t(unsigned(p.x)*axis/maxX), uint16_t(unsigned(p.y)*axis/maxY)};
}
inline Pos landscape(Pos p) {return {p.y,uint16_t(axis-p.x)};}
inline bool inside(Y7Rect r,Pos p) {
    unsigned x=p.x*Y7_W, y=p.y*Y7_H;
    return x>=r.left*axis && x<r.right*axis && y>=r.top*axis && y<r.bottom*axis;
}
inline bool intercept(Y7Rect r,Finger f) {
    if(!y7valid(r) || f.palm || unsigned(f.x)>maxX || unsigned(f.y)>maxY)return false;
    const Pos p=raw(f);
    // Suppress direct touch in both the visible panel and the region that
    // Assistive Control sees before WindowServer rotates this contact.
    return inside(r,landscape(p)) || inside(r,p);
}
inline bool fresh(uint64_t now, uint64_t updated) {
    return updated && now>=updated && now-updated<Y7_TTL_NS;
}
struct Batch {
    Finger direct[10];
    unsigned size;
    bool start,hold,end;
    Pos at;
};
struct Router {
    unsigned seen, converted;
    uint8_t owner;
    Pos last;
    // Track by hardware contact ID, not by report order. Never fabricate
    // a fresh direct-touch down in the middle of a converted gesture.
    Batch route(const Finger *p,unsigned n,Y7Rect r) {
        Batch b{};
        unsigned mask=0;
        uint8_t first=0;
        for(unsigned i=0;i<n && i<10;i++) {
            const Finger f=p[i];
            if(!f.id || f.id>10)continue;
            const unsigned bit=1u<<f.id;
            if(mask&bit)continue;
            mask|=bit;
            if(!(seen&bit) && intercept(r,f)){
                converted|=bit;
                if(!first && !owner)first=f.id;
            }
            if(!(converted&bit)) {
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
        return b;
    }
};
} // namespace y7
