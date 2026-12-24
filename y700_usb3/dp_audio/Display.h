// SPDX-License-Identifier: GPL-2.0-only
// SM8750 SST. Register fields and SDP format per Qualcomm MSM DP, Linux v6.18.
// Does not initiate AUX, link training, modesetting, routing or power changes.
#pragma once
#include "DpEdid.h"

namespace y700dpa {
struct Link {
    sm8750dp::DpLink trained{};
    uint64_t generation=0;
    unsigned selected=0;
    bool hpd=false, video=false, sst=false;
    bool valid() const {
        return selected==1 && generation && hpd && video && sst &&
               sm8750dp::validDpLink(trained) && trained.rateKhz<=sm8750dp::kSm8750DpMaxRateKhz;
    }
};

// Inspect the complete EDID already read by the DP owner. Never concatenate
// the rates from one SAD with the depths or channels from a different SAD.
inline bool acceptsStereo(const uint8_t *edid,size_t bytes) {
    constexpr uint8_t magic[]={0,255,255,255,255,255,255,0};
    if (!edid || bytes<256 || bytes>sm8750dp::kEdidMaxBytes ||
        bytes!=128u*(1u+edid[126]) || edid[18]!=1 ||
        (edid[19]!=3 && edid[19]!=4) || !(edid[20]&0x80)) return false;
    for (unsigned i=0;i<8;i++) if (edid[i]!=magic[i]) return false;
    bool pcm=false;
    for (size_t start=0;start<bytes;start+=128) {
        auto b=edid+start;
        unsigned sum=0;
        for (unsigned i=0;i<128;i++) sum+=b[i];
        if (sum&255) return false;
        if (!start || b[0]!=2 || b[1]<3) continue;
        const unsigned end=b[2];
        if (end && (end<4 || end>127)) return false;
        pcm|=bool(b[3]&0x40); // CTA basic audio guarantees 2ch 16-bit at 48 kHz.
        for (unsigned i=4;i<end;) {
            const unsigned tag=b[i]>>5, len=b[i++]&31;
            if (i+len>end) return false;
            if (tag==1) {
                if (!len || len%3) return false;
                for (unsigned j=i;j<i+len;j+=3) {
                    if ((b[j]>>3)==1 && (b[j]&7)>=1 && (b[j+1]&4) && (b[j+2]&1))
                        pcm=true;
                }
            }
            i+=len;
        }
    }
    return pcm;
}

// A header byte and its DP parity occupy a 16-bit field. Process the low
// nibble first using the GF(16) multiply-by-two reduction x^4+x+1.
constexpr uint32_t header(uint8_t b) {
    auto twice=[](unsigned n) { return (n<<1)^((n&8)?0x13u:0u); };
    const unsigned lo=b&15;
    const unsigned rem=(b>>4)^lo^twice(lo);
    const unsigned parity=(twice(rem)<<4)|(twice(lo)^rem^twice(rem));
    return b|(parity<<8);
}
constexpr uint32_t pair(uint8_t low,uint8_t high) { return header(low)|(header(high)<<16); }

template<class Owner> class Display {
    using U=uint32_t;
    static constexpr U cfg=0x200, acr=0x210, sdp=0x228, source=0x22c;
    static constexpr U enables=(1u<<20)|0x66;
    static constexpr uint64_t base=sm8750dp::kDpLink;
    static_assert(base==0x0af55000 && 0x2ac+4<=sm8750dp::kDpLinkBytes);
    struct Entry { U off,mask,bits,before; };
    // All headers belong to this audio client. In particular, preserve the
    // ISRC HB3 field, VSC/HDR enables and the video FIFO watermark.
    Entry journal[15]{};
    unsigned used=0;
    Owner &owner;
    bool read(const Link &l,U off,U &v) {
        if (!owner.accessible(l)) return false;
        v=owner.rd(base+off);
        return v!=~0u;
    }
    bool write(const Link &l,U off,U mask,U bits) {
        U old,after;
        if (!owner.current(l) || used>=15 || !read(l,off,old)) return false;
        bits&=mask;
        if ((old&mask)==bits) return true;
        if (!owner.current(l) || !owner.accessible(l)) return false;
        journal[used++]={off,mask,bits,old&mask};
        owner.wr(base+off,(old&~mask)|bits);
        return read(l,off,after) && (after&mask)==bits && owner.current(l);
    }
public:
    explicit Display(Owner &o):owner(o) {}
    bool videoReady(const Link &l) {
        using namespace sm8750dp;
        U ctrl,ready,config;
        return l.valid() && owner.current(l) && read(l,kLinkMainlinkCtrl,ctrl) && (ctrl&3)==1 &&
               read(l,kLinkMainlinkReady,ready) && (ready&1) && read(l,kLinkConfigCtrl,config) &&
               ((config>>4)&3)+1==l.trained.lanes;
    }
    bool available(const Link &l) {
        U audio,packets;
        return !used && videoReady(l) && read(l,cfg,audio) && !(audio&1) &&
               read(l,sdp,packets) && !(packets&enables);
    }
    bool start(const Link &l) {
        if (!available(l)) return false;
        const auto rate=l.trained.rateKhz;
        const U select=rate==162000 ? 0 : rate==270000 ? 1 : rate==540000 ? 2 : 3;
        const U level=l.trained.lanes==4 ? 5 : l.trained.lanes==2 ? 8 : 14;
        U isrc;
        if (!read(l,0x294,isrc)) return false;
        auto packet=[&](U reg,uint8_t hb1,uint8_t hb2,uint8_t hb3) {
            return write(l,reg,~0u,pair(0,hb1)) && write(l,reg+4,~0u,pair(hb2,hb3));
        };
        return packet(0x240,2,0,1) && packet(0x230,1,0x17,0x44) &&
               packet(0x2a8,0x84,0x1b,0x44) && packet(0x278,5,0x0f,0) &&
               packet(0x290,6,0x0f,uint8_t(isrc>>16)) &&
               write(l,source,3,0) && write(l,acr,0x80004130u,0x80004100u|(select<<4)) &&
               write(l,sm8750dp::kLinkLevels,31,level) && write(l,sdp,enables,enables) &&
               videoReady(l) && write(l,cfg,1,1);
    }
    bool streaming(const Link &l) {
        U a,b;
        return used && videoReady(l) && read(l,cfg,a) && (a&1) &&
               read(l,sdp,b) && (b&enables)==enables;
    }
    bool restore(const Link &l) {
        // Disable emission first. A revoked cable is not a revoked cleanup
        // lease. Never replay saved values onto a new display generation.
        while (used) {
            const auto &e=journal[used-1];
            U old;
            if (!read(l,e.off,old)) return false;
            if ((old&e.mask)!=e.before) {
                if ((old&e.mask)!=e.bits || !owner.accessible(l)) return false;
                owner.wr(base+e.off,(old&~e.mask)|e.before);
                U after;
                if (!read(l,e.off,after) || (after&e.mask)!=e.before) return false;
            }
            --used;
        }
        return true;
    }
};
} // namespace y700dpa
