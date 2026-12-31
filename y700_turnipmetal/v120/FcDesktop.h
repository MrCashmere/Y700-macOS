// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Read-only virtual view over an FC catalog, never a physical DP training request.
// The caller must separately own a validated scaling path; otherwise only native modes are offered.
#pragma once
#include "../DpExtTm03.h"
namespace y700v120 {
using erhaidpext::Catalog; using erhaidpext::Timing;
constexpr uint32_t Double=1u<<16;
struct Size {uint32_t w=0,h=0; constexpr bool operator==(const Size&) const=default;};
struct Selection {const Timing* physical=nullptr; Size desktop{}; bool scaled=false;};
inline Selection select(const Catalog &c,uint32_t generation,uint32_t id,uint32_t nativeId,bool scaleReady) {
    if(!generation || c.generation!=generation || !id || !c.count || c.count>erhaidpext::kLimit)return {};
    if(!c.find(c.activeId) || !c.find(nativeId))return {};
    for(uint32_t i=0;i<c.count;i++){
        const auto &t=c.items[i];
        if(t.id<1000 || t.id>=1000+erhaidpext::kLimit || !t.refreshHz || !erhaidpext::fits(t.width,t.height))return {};
        for(uint32_t j=0;j<i;j++)if(c.items[j].id==t.id)return {};
    }
    const bool doubled=(id&Double)!=0;
    // This is an FC publisher index, not a user-supplied physical timing.
    const Timing *m=c.find(id&~Double),*native=c.find(nativeId);
    if(!m || m->id<1000 || m->id>=1000+erhaidpext::kLimit || !erhaidpext::fits(m->width,m->height))return {};
    if(doubled && (!scaleReady || !native || native->width>=3840 || m->width!=native->width || m->height!=native->height))return {};
    return {m,doubled?Size{2*m->width-1,2*m->height}:Size{m->width,m->height},doubled};
}
inline Size sourceLimit(const Catalog &c,uint32_t generation,uint32_t nativeId,bool scaleReady){
    auto n=select(c,generation,nativeId,nativeId,false); if(!n.physical)return {};
    auto s=select(c,generation,nativeId|Double,nativeId,scaleReady);
    if(s.physical)return s.desktop;
    return scaleReady && n.desktop.w==3840 && n.desktop.h==2160 ? Size{6400,3600}:n.desktop;
}
}
