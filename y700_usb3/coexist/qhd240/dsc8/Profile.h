// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>

// One DSC 1.2 RGB 4:4:4 profile. Shared by the two DPU encoders and
// the DP packetizer. Use unsigned arithmetic even for signed BPG fields.
namespace qhd8 {
constexpr unsigned width=2560, height=1440, slices=4, sw=width/slices, sh=16;
constexpr unsigned bpc=8, bpp=8, chunk=sw*bpp/8, line=chunk*slices;
constexpr unsigned ceilDiv(uint64_t n,uint64_t d) { return unsigned((n+d-1)/d); }
constexpr unsigned groups=ceilDiv(sw,3), model=8192, initial=6144, xmit=512;
constexpr unsigned first=12, mux=48, sliceBits=chunk*sh*8;
constexpr unsigned extra=[] {
    unsigned n=3*(mux+4*bpc+2);
    while (n && (sliceBits-n)%mux) --n;
    return n;
}();
constexpr unsigned finalOffset=model-xmit*bpp+extra;
constexpr unsigned initialScale=8*model/(model-initial);
constexpr unsigned finalScale=8*model/(model-finalOffset);
constexpr unsigned nfl=ceilDiv(first*2048,sh-1);
constexpr unsigned sliceBpg=ceilDiv((model-initial+extra)*2048,groups*sh);
constexpr unsigned inc=2048*finalOffset/((finalScale-9)*(nfl+sliceBpg));
constexpr unsigned dec=groups/(initialScale-8);
constexpr unsigned decode=ceilDiv(model-initial+xmit*bpp+groups*first,bpp)-xmit;
static_assert(sw==640 && chunk==640 && height%sh==0 && (sliceBits-extra)%mux==0);
static_assert(decode==577 && inc<65536 && dec<4096 && finalScale>9);

// VESA DSC 1.2 8 bpc/8 bpp, not the pre-SCR 1.1 rate control set.
constexpr uint8_t threshold[]={14,28,42,56,70,84,98,105,112,119,121,123,125,126};
constexpr uint8_t minimum[]={0,0,1,1,3,3,3,3,3,3,5,5,5,9,12};
constexpr uint8_t maximum[]={4,4,5,6,7,7,7,8,9,10,10,11,11,12,13};
constexpr int8_t delta[]={2,0,0,-2,-4,-6,-8,-8,-8,-10,-10,-12,-12,-12,-12};

// DP parity is over the whole little-endian payload word, low nibble
// first. A header byte only needs two steps, a data word always eight.
constexpr uint8_t parity(uint32_t v,unsigned n=8) {
    unsigned hi=0,lo=0;
    while (n--) {
        unsigned x=(v&15)^hi;
        unsigned twice=(x<<1)^((x&8)?0x13u:0u);
        hi=lo^x^twice;
        lo=twice;
        v>>=4;
    }
    return uint8_t((lo<<4)|hi);
}
struct Packet {
    uint8_t bytes[128]{};
    constexpr void put(unsigned offset,unsigned value) {
        bytes[offset]=uint8_t(value>>8);
        bytes[offset+1]=uint8_t(value);
    }
    constexpr Packet() {
        bytes[0]=0x12;
        bytes[3]=(bpc<<4)|9;
        put(4,0x3000|(bpp<<4)); // block prediction, RGB conversion
        put(6,height); put(8,width); put(10,sh); put(12,sw); put(14,chunk);
        put(16,xmit); put(18,decode); bytes[21]=initialScale;
        put(22,inc); put(24,dec); bytes[27]=first;
        put(28,nfl); put(30,sliceBpg); put(32,initial); put(34,finalOffset);
        bytes[36]=3; bytes[37]=12; put(38,model); bytes[40]=6;
        bytes[41]=bytes[42]=11; bytes[43]=0x33;
        for (unsigned i=0;i<14;i++) bytes[44+i]=threshold[i];
        for (unsigned i=0;i<15;i++)
            put(58+i*2,(unsigned(minimum[i])<<11)|(unsigned(maximum[i])<<6)|(unsigned(delta[i])&63));
    }
    constexpr uint32_t word(unsigned i) const {
        uint32_t v=0;
        for (unsigned j=0;j<4;j++) v|=uint32_t(bytes[i*4+j])<<(8*j);
        return v;
    }
    constexpr uint32_t check(unsigned i) const {
        uint32_t v=0;
        for (unsigned j=0;j<4;j++) v|=uint32_t(parity(word(i*4+j)))<<(8*j);
        return v;
    }
};
constexpr Packet pps{};
constexpr unsigned data=0x1a8,words=22;
static_assert(data+4*words==0x200 && pps.word(21) && [] {
    for (unsigned i=words;i<32;i++) if (pps.word(i)) return false;
    return true;
}());
static_assert(parity(0x10,2)==0x23 && parity(0x7f,2)==0xa2);
} // namespace qhd8
