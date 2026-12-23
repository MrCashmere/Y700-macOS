// SPDX-License-Identifier: BSD-2-Clause-Patent
// RX slave DP1 audio, DP2 class H, DP3 compander. See sm8750.dtsi
// soundwire@6ad0000 qcom,ports-* and the SKU2 RX master port mapping.
bool SoundWire::headphones(bool enable) {
    struct P { unsigned interval, off, off2, lane, bits, pack, h, channels; };
    constexpr P ports[]={{3,0,0,1,1,0,0xf0,3},{63,0,0,0,7,0,0x63,1},{31,11,11,0,4,1,0xf0,3}};
    unsigned bank=1^(master.read(0x104c)&1);
    for(unsigned pass=enable?0u:1u;pass<=1;++pass,bank^=1) {
        unsigned b=bank*16;
        if(!write(0xe0+b,1)) return false;
        for(unsigned i=0;i<3;++i) {
            const auto &p=ports[i];
            unsigned base=0x100*(i+1), dest=0x1124+0x100*i, mb=dest+64*bank;
            unsigned mask=(pass && enable)?p.channels:0;
            if(!pass) {
                master.write(dest+8,p.bits);
                if(!update(base+2,15,0)||!write(base+3,p.bits)) return false;
            }
            if(!write(base+b+0x22,p.interval)||!write(base+b+0x24,p.off)||
               !write(base+b+0x28,p.lane)||
               !write(base+b+0x20,mask)||!verify(base+b+0x20,255,mask)) return false;
            unsigned config=(mask<<24)|(p.off2<<16)|(p.off<<8)|p.interval;
            master.write(mb,config);
            master.write(mb+4,p.lane);
            if(i) master.write(mb+20,p.pack);
            master.write(mb+16,p.h);
            if(master.read(mb)!=config) return false;
        }
        if(!switchBank(bank)) return false;
    }
    return true;
}
