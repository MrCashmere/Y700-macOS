// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "Profile.h"
#include "Y700Dp.h"
#include "Display.h"

namespace qhd8 {
using namespace sm8750dp;
constexpr unsigned clockKhz=972680, ht=2720, vt=1490, symbols=(chunk/2+1)*slices;
constexpr DpExternalTiming target{{ht,width,32,80,48,true},{vt,height,5,42,3,false},
    clockKhz*1000,uint32_t(((uint64_t(clockKhz)*1000<<16)+ht*vt/2)/(ht*vt))};
constexpr bool linkOk(DpLink l) {return l.lanes==2 && l.rateKhz==kDpHbr3Khz;}
inline bool exact(const EdidInfo &e) {
    if (e.tile.multiTile() || e.modeCount>EdidInfo::kMaxModes) return false;
    for (unsigned i=0;i<e.modeCount;i++) {
        auto &t=e.modes[i].timing;
        if (e.modes[i].rgb && t.separateSync && !t.interlaced && t.pixelKhz==clockKhz &&
            t.hActive==width && t.hBlank==160 && t.hSyncOffset==48 && t.hSyncWidth==32 &&
            t.hSyncPositive && t.vActive==height && t.vBlank==50 && t.vSyncOffset==3 &&
            t.vSyncWidth==5 && !t.vSyncPositive) return true;
    }
    return false;
}
template<class Io> bool candidate(Io &io,const DpReceiverCaps &caps,const EdidInfo &edid,
                                 const uint8_t *bytes,size_t length,unsigned lanes) {
    if (lanes!=2 || caps.revision<0x14 || caps.hasSinkCount() || caps.maxRateKhz<kDpHbr3Khz ||
        caps.maxLanes<2 || !exact(edid) || !y700dpa::acceptsStereo(bytes,length)) return false;
    uint8_t d[16]{},fec=0;
    if (io.auxRead(0x60,d,sizeof d)!=DpAuxStatus::Ack ||
        io.auxRead(0x90,&fec,1)!=DpAuxStatus::Ack) return false;
    const unsigned speed=d[11]&15; // mode 0 values 1..14 cover 243.17 Mpix/s per slice
    return (fec&1) && fec!=255 && (d[0]&1) && d[0]!=255 && d[1]==0x21 &&
        (d[4]&8) && (d[5]&15)<=7 && (d[6]&1) && (d[9]&1) && (d[10]&2) &&
        speed && speed!=15 && d[12]>=8 && d[12]!=255;
}

// Keep full pixel MSA, including M/N. For each slice allow one EOC
// symbol per lane. Use FEC-corrected symbol rate for TU scheduling.
// SSC and PCM headroom are an admission check, not extra video bytes.
constexpr uint64_t num=uint64_t(clockKhz)*symbols*1024016;
constexpr uint64_t den=uint64_t(kDpHbr3Khz)*width*1000000;
static_assert((num+uint64_t(clockKhz)*symbols*6000+uint64_t(1536)*width*1000000/16)*64<den*62);
struct Transfer {
    unsigned tu=0,valid=0,delay=0;
    constexpr Transfer() {
        uint64_t best=~0ull;
        for (unsigned size=32;size<=64;size++) {
            const unsigned v=ceilDiv(num*size,den);
            const uint64_t error=den*v-num*size;
            if (v+2>size || error>=best) continue;
            unsigned slack=ceilDiv(error*(ceilDiv(symbols,v)+1),num);
            unsigned start=size-v+slack+ceilDiv(4*kDpHbr3Khz,clockKhz);
            if (start*clockKhz>=(ht-width-4)*kDpHbr3Khz) continue;
            tu=size; valid=v; delay=start; best=error;
        }
    }
};
constexpr Transfer schedule{};
static_assert(schedule.tu>=32 && schedule.valid+2<=schedule.tu && schedule.delay<128);
inline bool msa(DpLink l,DpMsaTu &m,uint32_t &tu,uint32_t &boundary) {
    if (!linkOk(l)) return false;
    m={};
    m.hTotal=ht; m.vTotal=vt; m.hActive=width; m.vActive=height;
    m.hStart=112; m.vStart=47; m.hBlank=ht-width; m.vBlank=vt-height;
    m.hSyncWidth=32; m.vSyncWidth=5; m.hSyncPositive=true; m.misc0=0x20;
    m.nvid=kDpNvid;
    m.mvid=uint32_t((uint64_t(clockKhz)*m.nvid+l.rateKhz/2)/l.rateKhz);
    m.tuSize=schedule.tu; m.validSymbols=schedule.valid;
    tu=schedule.tu-1; boundary=(schedule.delay<<16)|schedule.valid;
    return true;
}

// All offsets relative to the stream-0 LINK window. P0 follows LINK by 4 KiB.
constexpr unsigned fecMask=0x03c01000,control=0x180,dto=0x107c,count=0x1084,flush=0x2f8;
constexpr unsigned dtoValue=(3u<<16)|(1u<<8)|9u; // 1:3, DTO and continuous PPS
constexpr unsigned clocks=ceilDiv(line,6);
constexpr unsigned pad=(3-line%3)%3;
constexpr unsigned be=1u<<(((line-1)%12)/3);
constexpr unsigned packetizer=1|(pad<<3)|((slices-1)<<5)|(be<<10)|(chunk<<16);
static_assert(clocks==427 && pad==2 && be==2);

struct Transport {
    bool fec=false,decoder=false,source=false;
    uint32_t saved[31]{},oldCtrl=0,oldDto=0,oldCount=0;
    static_assert(0x184+sizeof(saved)==0x200);

    template<class Io> static bool get(Io &io,unsigned a,unsigned expect) {
        uint8_t v=0;
        return io.auxRead(a,&v,1)==DpAuxStatus::Ack && v==expect;
    }
    template<class Io> static bool set(Io &io,unsigned a,uint8_t v) {
        return io.auxWrite(a,&v,1)==DpAuxStatus::Ack && get(io,a,v);
    }
    // Arm FEC before training. Never take over an enabled decoder or an
    // existing FEC/error-counter session. Remember ambiguous AUX writes.
    template<class Io> bool prepare(Io &io) {
        if (fec || decoder || source || !get(io,0x120,0) || !get(io,0x160,0)) return false;
        const uint8_t clear=3; // discard stale enable and disable indications (W1C)
        if (io.auxWrite(0x280,&clear,1)!=DpAuxStatus::Ack) return false;
        uint8_t status=0;
        if (io.auxRead(0x280,&status,1)!=DpAuxStatus::Ack || (status&3)) return false;
        fec=true;
        return set(io,0x120,1);
    }
    template<class Io> bool healthy(Io &io) const {
        uint8_t status=0;
        return !fec || (decoder && source && get(io,0x120,1) && get(io,0x160,1) &&
            io.auxRead(0x280,&status,1)==DpAuxStatus::Ack && !(status&2));
    }
    template<class Io,class Read,class Write,class Current>
    bool enable(Io &io,Read rd,Write wr,Current current) {
        if (!fec || decoder || source || !current() || !get(io,0x120,1)) return false;
        oldCtrl=rd(0); oldDto=rd(dto); oldCount=rd(count);
        if ((oldCtrl&0x1000) || oldDto || oldCount==~0u || rd(control) ||
            (rd(0x200)&1) || (rd(0x228)&0x100066) || rd(flush)) return false;
        for (unsigned i=0;i<31;i++) saved[i]=rd(0x184+4*i);
        source=true;
        auto put=[&](unsigned a,uint32_t v) {
            if (!current()) return false;
            wr(a,v);
            return rd(a)==v;
        };
        if (!put(0,oldCtrl|fecMask)) return false;
        for (unsigned i=0;;i++) {
            uint8_t v=0;
            if (!current() || io.auxRead(0x280,&v,1)!=DpAuxStatus::Ack || v==255) return false;
            if (v&2) return false;
            if (v&1) break;
            if (i==39) return false;
            io.delayUs(500);
        }
        decoder=true;
        if (!set(io,0x160,1) || !put(0x184,0x007f1000) || !put(0x188,0x00a22300)) return false;
        for (unsigned i=0;i<7;i++) if (!put(0x18c+4*i,pps.check(i))) return false;
        for (unsigned i=0;i<words;i++) if (!put(data+4*i,pps.word(i))) return false;
        if (!put(count,clocks-1) || !put(dto,dtoValue) || !put(control,packetizer) || !current()) return false;
        if (rd(flush)) return false;
        wr(flush,1); // W1S only the PPS bit, never replay another client's flush
        return current();
    }
    template<class Io,class Read,class Write>
    bool stop(Io &io,Read rd,Write wr,bool attached) {
        if (source) {
            wr(control,0); wr(dto,oldDto); wr(count,oldCount);
            for (unsigned i=0;i<31;i++) wr(0x184+4*i,saved[i]);
            wr(0,(rd(0)&~fecMask)|(oldCtrl&fecMask));
            if (rd(control) || rd(dto)!=oldDto || rd(count)!=oldCount ||
                ((rd(0)^oldCtrl)&fecMask)) return false;
            for (unsigned i=0;i<31;i++) if (rd(0x184+4*i)!=saved[i]) return false;
            source=false;
        }
        // A new physical sink must never receive the previous sink's undo.
        if (!attached) { decoder=fec=false; return true; }
        if (decoder && !set(io,0x160,0)) return false;
        decoder=false;
        if (fec && !set(io,0x120,0)) return false;
        fec=false;
        return true;
    }
};
} // namespace qhd8
