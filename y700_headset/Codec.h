// SPDX-License-Identifier: GPL-2.0-only
// Register definitions and event sequencing adapted from yzddmr6/linux-sm8750
// 658c139d sound/soc/codecs/{wcd939x,wcd-clsh-v2,lpass-rx-macro}.c.
#pragma once
namespace y700audio {
struct Step { unsigned reg, mask, value, delayUs; };
// WCD939x headphones: enable the DAC and compander while RX is still muted,
// start flyback and buck, let both references settle before enabling the PA.
constexpr Step enableHP[] = {
    {0x3405,255,0,0},{0x3008,1,1,0},{0x3408,7,7,0},{0x3409,7,7,0},
    {0x30d9,0x80,0,0},{0x344e,12,12,0},{0x3140,63,29,0},{0x3141,63,29,0},
    {0x3414,3,3,5000},{0x313a,2,0,0},
    {0x3008,6,4,0},{0x30a8,0xf0,0x80,0},{0x30af,0xe0,0xa0,100},
    {0x3099,2,2,0},{0x3098,255,0x1c,0},{0x30a5,0xe0,0xe0,0},
    {0x3008,64,64,100},{0x30af,0xe0,0xe0,500},{0x30c7,255,0xaa,100},
    {0x3008,8,8,0},{0x3008,128,128,500},{0x3099,2,0,0},{0x3098,255,0x3a,500},
    {0x3009,12,8,0},{0x30a8,0xf0,0xd0,0},{0x3009,48,48,2500},
    {0x3465,7,3,0},{0x3466,7,3,0},{0x3009,192,192,7000},{0x313a,2,2,0}
};
constexpr Step disableHP[] = {
    {0x3009,192,0,7000},{0x3465,7,0,0},{0x3466,7,0,0},{0x3009,60,0,0},
    {0x3008,64,0,100},{0x3008,128,0,500},{0x30a8,0xf0,0x70,0},
    {0x3008,12,0,0},{0x3414,3,0,0},{0x3140,63,1,0},{0x3141,63,1,0},
    {0x344e,12,0,0},{0x3409,7,0,0},{0x3408,7,0,0},{0x3008,1,0,0}
};
template<class Bus,class Delay> bool codec(Bus &bus,bool on,Delay wait) {
    bool ok=true;
    const Step *seq=on?enableHP:disableHP;
    const unsigned n=(on?sizeof(enableHP):sizeof(disableHP))/sizeof(Step);
    for(unsigned i=0;i<n;++i) {
        const Step &s=seq[i];
        if(!bus.update(s.reg,s.mask,s.value) || !bus.verify(s.reg,s.mask,s.value)) {
            ok=false;
            if(on) return false;
        }
        if(s.delayUs) wait(s.delayUs);
    }
    return ok;
}
// LPASS 2.5+ RX0/RX1 interpolators, companders and class-H DSM.
template<class M> bool rxPath(M &m,bool on) {
    auto set=[&](unsigned reg,unsigned mask,unsigned value) {
        m.write(reg,(m.read(reg)&~mask)|(value&mask));
        return (m.read(reg)&mask)==(value&mask);
    };
    bool ok=true;
    if(on) {
        ok &= set(0x200,1,1);
        ok &= set(0x20c,63,0x1c);
        ok &= set(0x208,7,0);
    }
    for(unsigned i=0;i<2;++i) {
        unsigned path=0x400+0xc0*i, mux=0x180+8*i, comp=0x800+0x40*i;
        if(on) {
            ok &= set(mux,255,5+i);
            ok &= set(mux+4,0xf0,0);
            ok &= set(path,0x7f,0x34);
            ok &= set(path+0x10,3,3);
            ok &= set(path+0x14,255,0xf4); // -12 dB prior to PCM attenuation
            ok &= set(comp,7,1);
            ok &= set(comp,2,2);
            ok &= set(comp,2,0);
            ok &= set(path+4,0x42,0x42);
            ok &= set(path+0x40,1,1);
        } else {
            ok &= set(path,16,16);
            ok &= set(comp,4,4);
            ok &= set(path+4,0x42,0);
            ok &= set(comp,7,0);
            ok &= set(path+0x40,1,0);
            ok &= set(path,0x30,0);
            ok &= set(mux,255,0);
        }
    }
    if(!on) ok &= set(0x200,1,0);
    return ok;
}
}
