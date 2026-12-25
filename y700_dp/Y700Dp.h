// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <Sm8750AdspContract.h>
#include "DpExt.h"
#include "DpPort.h"
#include "DpExternalModes.h"

extern "C" int y700_dp_snapshot(Sm8750PortEvent *out);
extern "C" int y700_dp_acquire(unsigned orientation, unsigned lanes);
extern "C" int y700_dp_current(void);
extern "C" void y700_dp_release(void);

namespace y700dp {
using namespace sm8750dp;
inline bool mixed(const PortState &p) {
    return p.seen && p.attached && p.dp && p.svid==kSvidDp && p.mux==kMuxUsb3Dp &&
           (p.pin==4 || p.pin==6) && p.orientation<=1 && plugPlan(p).usb3;
}
inline bool route(const PortState &p) {
    const auto plan = plugPlan(p);
    return p.seen && p.attached && p.dp && p.hpd && p.svid == kSvidDp && plan.drive &&
           p.mux == (plan.lanes == 4 ? kMuxDp4 : kMuxUsb3Dp);
}
// Registration races the GLINK receive thread. Replay only if the snapshot
// is newer than every valid port-0 report already observed, including detach.
struct Reports {
    PortState port{};
    uint32_t sequence = 0, cable = 0;
    bool reset = false, irq = false;
    bool accept(const Sm8750PortEvent *raw) {
        if (!raw || raw->length != kNotifyBytes) return false;
        auto e = decodePortEvent(raw->data, raw->length);
        const uint32_t delta = raw->sequence - sequence;
        if (!e.valid || e.port != 0 || (port.seen && (!delta || delta >= 0x80000000u)))
            return false;
        sequence = raw->sequence;
#ifdef Y700_DOCK_SLEEP
        // Match y700pan::displayReady on all pins. Consume a conflicting
        // report as a DP exit so neither an old route nor its IRQ survives.
        if (e.svidPayload && e.svidPayload!=e.svid) e.dp=false;
#endif
        const auto step = portStep(port, e);
        // Keep a D/F hub alive across monitor HPD, but reject even a
        // coalesced detach/reattach with the same pin and orientation.
#ifndef Y700_DOCK_SLEEP
        if (e.svidPayload && e.svidPayload!=e.svid && mixed(port)) port.dp=false;
#endif
        if (mixed(port)!=mixed(step.before) ||
            (mixed(port) && (step.changes & (kChOrientation | kChPin | kChMux)))) ++cable;
        if (!route(port) || (step.changes & (kChOrientation | kChPin | kChMux))) {
            reset = true;
            irq = false;
        }
        irq |= e.dp && e.hpd && e.irq;
        return true;
    }
};

// The IOMFB polls at 500 ms. Retry a busy switch, a sink still waking, or
// a transient AUX failure after 0.5, 1, 2 and 4 seconds. No extra idle timer.
struct Retry {
    unsigned attempts = 0, ticks = 0;
    void clear() { attempts = ticks = 0; }
    void arm() {
        if (attempts < 4) ticks = 1u << attempts++;
    }
    bool tick() { return ticks && !--ticks; }
};

template<class Join, class Sleep>
bool joinParent(Join join, Sleep sleep) {
    // DWC3 publishes itself before joining the power plane.
    for (unsigned i = 0; i < 10; ++i) {
        if (join()) return true;
        if (i != 9) sleep(20);
    }
    return false;
}

// Only QHD may exceed the original 600 MHz single-pixel envelope. Keep
// both pixels on an integral kHz clock, including the UHD split path.
constexpr bool scanout(unsigned w, unsigned h, uint64_t clock, uint64_t pixels) {
    const bool uhd=erhaidpext::rgb565(w,h);
    const bool qhd=w==2560 && h==1440;
    if (!erhaidpext::fits(w,h) || !pixels || !clock ||
        clock>(uhd ? 594000000u : qhd ? 1000000000u : 600000000u) ||
        clock%((uhd || clock>600000000) ? 2000 : 1000)) return false;
    const auto hz=(clock+pixels/2)/pixels;
    return hz>=erhaidpext::kMinRefreshHz && hz<=(uhd ? 60u : erhaidpext::kMaxRefreshHz);
}
constexpr bool supports(const DpExternalTiming &m) {
    const auto &h = m.horizontal, &v = m.vertical;
    if ((erhaidpext::rgb565(h.active,v.active) || m.pixelHz>600000000) &&
        ((h.syncWidth | h.total) & 1)) return false;
    if (!h.syncWidth || !v.syncWidth || h.syncWidth>0x7fff || v.syncWidth>0x7fff ||
        !h.frontPorch || !v.frontPorch ||
        h.total != h.active + h.syncWidth + h.backPorch + h.frontPorch ||
        v.total != v.active + v.syncWidth + v.backPorch + v.frontPorch) return false;
    const uint64_t total = uint64_t(h.total) * v.total;
    return scanout(h.active,v.active,m.pixelHz,total) &&
           ((uint64_t(m.pixelHz)<<16)+total/2)/total == m.refresh16_16;
}
constexpr erhaidpext::Timing entry(const DpExternalTiming &m,uint32_t id) {
    const auto &h=m.horizontal,&v=m.vertical;
    return {id,h.active,v.active,(m.refresh16_16+32768u)>>16,m.pixelHz,
            h.frontPorch,h.syncWidth,h.backPorch,v.frontPorch,v.syncWidth,v.backPorch,
            unsigned(h.positiveSync) | (unsigned(v.positiveSync)<<1)};
}
constexpr bool baseline(const DpExternalTiming &m) {
    const auto t=entry(m,0);
    return t.width==1920 && t.height==1080 && t.refreshHz==60 && t.pixelHz<=185000000;
}
// Retain the known-good VIC 16 on initial connection. A menu selection
// must match the entire EDID timing again after re-training the link.
inline const DpExternalTiming *select(const DpExternalModes &modes,erhaidpext::Timing want={}) {
    if (modes.count > DpExternalModes::kMaxModes) return nullptr;
    const DpExternalTiming *matched = nullptr;
    uint32_t best=UINT32_MAX;
    for (size_t i = 0; i < modes.count; ++i) {
        const auto &m = modes.modes[i];
        if (!supports(m)) continue;
        if (want.id) {
            if (entry(m,modes.timingId(i)) == want) return &m;
            continue;
        }
        if (baseline(m) && m.pixelHz==148500000 && m.horizontal.total==2200 && m.vertical.total==1125) return &m;
        const unsigned hz=entry(m,0).refreshHz;
        // Prefer a one-pixel path for initial connect and recovery. A
        // user-requested timing above still requires an exact match.
        const unsigned score=baseline(m)?0:1+(hz>60?hz-60:60-hz)+
            (erhaidpext::wideBus(entry(m,0))?256u:0u);
        if (score<best || (score==best && m.pixelHz<matched->pixelHz)) {
            best=score;
            matched=&m;
        }
    }
    return matched;
}
// CTA-861 progressive HD VICs. These are interpreted only for short video
// descriptors the parser actually found (never inferred from the panel).
constexpr DpTiming hdVic(unsigned vic) {
    switch (vic) {
        case 1: return {25175,640,160,16,96,480,45,10,2,false,false};
        case 4: return {74250,1280,370,110,40,720,30,5,5,true,true};
        case 19:return {74250,1280,700,440,40,720,30,5,5,true,true};
        case 31:return {148500,1920,720,528,44,1080,45,4,5,true,true};
        case 32:return {74250,1920,830,638,44,1080,45,4,5,true,true};
        case 33:return {74250,1920,720,528,44,1080,45,4,5,true,true};
        case 34:return {74250,1920,280,88,44,1080,45,4,5,true,true};
        case 41:return {148500,1280,700,440,40,720,30,5,5,true,true};
        case 47:return {148500,1280,370,110,40,720,30,5,5,true,true};
        case 60:return {59400,1280,2020,1760,40,720,30,5,5,true,true};
        case 61:return {74250,1280,2680,2420,40,720,30,5,5,true,true};
        case 62:return {74250,1280,2020,1760,40,720,30,5,5,true,true};
        case 63:return {297000,1920,280,88,44,1080,45,4,5,true,true};
        case 64:return {297000,1920,720,528,44,1080,45,4,5,true,true};
        // CTA UHD codes not materialized by the base parser. Preserve
        // exact totals (including the long 24/48 Hz front porch).
        case 103:return edid_detail::vicTiming(93);
        case 104:return edid_detail::vicTiming(94);
        case 96:case 106:return {594000,3840,1440,1056,88,2160,90,8,10,true,true};
        case 114:case 116:return {594000,3840,1660,1276,88,2160,90,8,10,true,true};
        default:return {};
    }
}
// Work in-place: the kernel worker has a small stack. Drop duplicates
// and link-ineligible modes before applying the 16-entry IOMFB limit.
inline void filterModes(EdidInfo &edid,DpLink link={kDpHbr3Khz,4}) {
    if (edid.modeCount > EdidInfo::kMaxModes || edid.tile.multiTile() || !validDpLink(link)) {
        edid.modeCount = 0;
        return;
    }
    size_t kept = 0;
    auto retain = [&](EdidMode mode) {
        const auto &t = mode.timing;
        if (!mode.rgb || !dpStreamFits(t,link) || !t.hSyncOffset || !t.vSyncOffset ||
            !scanout(t.hActive,t.vActive,uint64_t(t.pixelKhz)*1000,
                     uint64_t(t.hActive+t.hBlank)*(t.vActive+t.vBlank))) return;
        if ((erhaidpext::rgb565(t.hActive,t.vActive) || t.pixelKhz>600000) &&
            ((t.hBlank|t.hSyncWidth)&1)) return;
        for (size_t i=0;i<kept;++i) {
            const auto &u=edid.modes[i].timing;
            if (t.pixelKhz==u.pixelKhz && t.hActive==u.hActive && t.vActive==u.vActive &&
                t.hBlank==u.hBlank && t.vBlank==u.vBlank &&
                t.hSyncOffset==u.hSyncOffset && t.hSyncWidth==u.hSyncWidth &&
                t.vSyncOffset==u.vSyncOffset && t.vSyncWidth==u.vSyncWidth &&
                t.hSyncPositive==u.hSyncPositive && t.vSyncPositive==u.vSyncPositive) {
                if (mode.vic==16) edid.modes[i].vic=16;
                return;
            }
        }
        if (kept<EdidInfo::kMaxModes) edid.modes[kept++]=mode;
    };
    for (size_t i=0;i<edid.modeCount;++i) retain(edid.modes[i]);
    // Only ordinary CTA RGB SVDs set these bits. A Y420-only data block
    // does not authorize RGB8, even when the framebuffer is RGB565.
    for (unsigned vic=116;vic && kept<EdidInfo::kMaxModes;--vic) {
        if (!edid.hasVic(uint8_t(vic))) continue;
        const auto t=hdVic(vic);
        if (t.pixelKhz) retain({t,uint8_t(vic),true});
    }
    // Reserve the safe connection mode even when the generic mode list
    // would put sixteen detailed timings ahead of a CTA descriptor.
    for (size_t i=0;i<kept;i++) {
        if (edid.modes[i].vic!=16) continue;
        const auto preferred=edid.modes[i];
        for (size_t j=i;j>0;--j) edid.modes[j]=edid.modes[j-1];
        edid.modes[0]={preferred.timing,0,preferred.rgb};
        break;
    }
    if (kept>DpExternalModes::kMaxModes) {
        // Preserve a recovery raster and the fastest real QHD and UHD
        // timings even on displays with many legacy HD timings. Preserve
        // order for ordinary lists, including the original QHD monitor.
        size_t first=0;
        auto reserve=[&](unsigned width,unsigned height,bool recovery) {
            size_t found=kept;
            unsigned best=0;
            for(size_t i=first;i<kept;i++){
                const auto &t=edid.modes[i].timing;
                if(t.hActive!=width || t.vActive!=height)continue;
                const uint64_t pixels=uint64_t(width+t.hBlank)*(height+t.vBlank);
                unsigned hz=unsigned((uint64_t(t.pixelKhz)*1000+pixels/2)/pixels);
                if(recovery && (hz!=60 || t.pixelKhz>185000))continue;
                if(hz>best){best=hz;found=i;}
            }
            if(found==kept)return;
            const auto selected=edid.modes[found];
            for(size_t i=found;i>first;--i)edid.modes[i]=edid.modes[i-1];
            edid.modes[first++]={selected.timing,0,true};
        };
        reserve(1920,1080,true);
        reserve(2560,1440,false);
        reserve(3840,2160,false);
    }
    edid.modeCount=kept;
}
static_assert(erhaidpext::kLimit==DpExternalModes::kMaxModes);
inline bool catalog(erhaidpext::Catalog &out,const DpExternalModes &modes,uint32_t active) {
    out.count=out.activeId=0;
    if (!modes.count || modes.count>erhaidpext::kLimit) return false;
    for (size_t i=0;i<modes.count;++i) {
        const auto &m=modes.modes[i];
        if (!supports(m)) continue;
        const auto id=modes.timingId(i);
        out.items[out.count++]=entry(m,id);
        if (id==active) out.activeId=id;
    }
    return out.activeId!=0;
}
inline bool sameMenu(const erhaidpext::Catalog &a,const erhaidpext::Catalog &b) {
    if (!a.count || a.count!=b.count || a.count>erhaidpext::kLimit) return false;
    for (unsigned i=0;i<a.count;++i)
        if (!(a.items[i]==b.items[i])) return false;
    return true;
}
// Protected by the DP service lock. Crossing a physical connection, losing
// a mode or rolling back invalidates every outstanding IOMFB request.
struct Menu {
    erhaidpext::Catalog live{};
    erhaidpext::Timing requested{};
    bool busy=false;
    uint32_t rejected=0;
    bool queue(uint32_t generation,uint32_t id) {
        if (busy || requested.id || !generation || generation!=live.generation) return false;
        const auto *t=live.find(id);
        if (!t) return false;
        if (id!=live.activeId) requested=*t;
        return true;
    }
    bool changing() const {return busy || requested.id;}
    erhaidpext::Timing begin(bool reset) {
        busy=true;
        auto t=requested;
        requested={};
        return reset?erhaidpext::Timing{}:t;
    }
    void finish(erhaidpext::Catalog &next,bool newConnection,erhaidpext::Timing failed={}) {
        if (newConnection) rejected=0;
        if (failed.id) {
            const auto *t=next.find(failed.id);
            if (t && *t==failed && failed.id!=next.activeId &&
                failed.id-DpExternalModes::kFirstTimingId<erhaidpext::kLimit)
                rejected |= 1u<<(failed.id-DpExternalModes::kFirstTimingId);
        }
        if (rejected) {
            uint32_t kept=0;
            for (uint32_t i=0;i<next.count;++i) {
                const auto &t=next.items[i];
                const uint32_t index=t.id-DpExternalModes::kFirstTimingId;
                if (t.id!=next.activeId && index<erhaidpext::kLimit && (rejected&(1u<<index))) continue;
                next.items[kept++]=t;
            }
            next.count=kept;
        }
        if (newConnection || failed.id || !sameMenu(live,next)) {
            if (++live.generation==0) ++live.generation;
        }
        next.generation=live.generation;
        live=next;
        busy=false;
    }
    bool permit(uint32_t generation,uint32_t id,bool flip) const {
        if (changing() || !generation || generation!=live.generation || id!=live.activeId) return false;
        const auto *t=live.find(id);
        return t && erhaidpext::doubleBuffered(t->width,t->height)==flip;
    }
};
struct Lease {
    unsigned orientation = 0, lanes = 0;
    bool current(const PortState &p) const {
        return lanes && route(p) && p.orientation == orientation &&
               plugPlan(p).lanes == lanes && y700_dp_current() == 1;
    }
    bool acquire(const PortState &p,bool data=false) {
        if (lanes || !(route(p) || (data && mixed(p)))) return false;
        const auto n = plugPlan(p).lanes;
        if (y700_dp_acquire(p.orientation, n) != 1) return false;
        orientation = p.orientation;
        lanes = n;
        return true;
    }
    void release() {
        if (lanes) y700_dp_release();
        lanes = 0;
    }
};
} // namespace y700dp
