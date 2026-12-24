// SPDX-License-Identifier: GPL-2.0-only
// Included in the isolated Sm8750DpOut TU under its IOLock. DT offsets
// are MDSS-relative. The existing driver maps MDP at MDSS + 0x1000.
constexpr uint32_t kDce=0x83000-0x1000,kDscActive=0xe8,kDscFlush=0x104;
constexpr uint32_t kPair=(1u<<4)|(1u<<5),kDscFlushBit=1u<<22;
constexpr uint32_t enc(unsigned i) {return kDce+0x100+i*0x100;}
constexpr uint32_t ctl(unsigned i) {return kDce+0xf00+i*0x80;}
static_assert(ctl(1)+0x24<kMdpBytes);
constexpr auto kBus=erhaidpext::busTiming(y700dp::entry(qhd8::target,0));
constexpr unsigned kStart=kBus.hsync+kBus.hbp;
constexpr unsigned kDscWindow=kStart|((kStart+qhd8::clocks-1)<<16);
constexpr unsigned kDscConfig=0x1000u|config2(true);
constexpr uint32_t halfwords(unsigned lo,unsigned hi) {return lo|(hi<<16);}
template<class T,unsigned N>
constexpr unsigned pack(const T (&a)[N],unsigned start,unsigned bits,unsigned n) {
    unsigned result=0;
    for (unsigned i=0;i<n && i+start<N;i++)
        result|=(unsigned(a[i+start])&((1u<<bits)-1))<<(bits*i);
    return result;
}

// DSC 1.2 registers, two slices per encoder. Each PP supplies half a
// frame. Both encoders use the full stream picture size in the PPS.
struct Pair {
    bool owned=false;
    struct Record {uint32_t off,old,expected;};
    Record journal[68]{};
    unsigned used=0;
    uint32_t cfg2=0,window=0;
    bool idle() const {
        if (owned || mmioRd(kDce) || mmioRd(kCtl1+kDscActive)) return false;
        for (unsigned i=0;i<6;i++) {
            unsigned b=kCtlBase+i*kCtlStride;
            if ((mmioRd(b+kDscActive)&kPair) || (mmioRd(b+kCtlFlush)&kDscFlushBit)) return false;
        }
        for (unsigned i=0;i<2;i++) {
            if (mmioRd(ctl(i))!=15 || mmioRd(ctl(i)+4) || mmioRd(ctl(i)+16) ||
                mmioRd(enc(i)) || mmioRd(enc(i)+0x30)) return false;
        }
        return y700_dp_current();
    }
    bool write(unsigned off,unsigned value) {
        if (used>=sizeof(journal)/sizeof(journal[0]) || !y700_dp_current()) return false;
        auto old=mmioRd(off);
        if (old==~0u) return false;
        journal[used++]={off,old,value};
        mmioWr(off,value);
        return mmioRd(off)==value;
    }
    bool enable() {
        using namespace qhd8;
        if (!idle()) return false;
        cfg2=mmioRd(kIntf0+kIntfConfig2); window=mmioRd(kIntf0+kIntfDataHctl);
        if (cfg2==~0u || window==~0u) return false;
        owned=true;
        constexpr unsigned lines=ceilDiv(xmit+47+2*3*84,sw);
        constexpr unsigned sliceCount=slices/2;
        constexpr unsigned common=3|(sliceCount<<7); // split and multiplex
        constexpr unsigned df=((1200/sliceCount-1)<<18)|(1<<9)|lines;
        constexpr unsigned config=(2u<<28)|(1u<<20)|((bpp<<4)<<10)|(9<<6)|(1<<4)|bpc;
        constexpr unsigned rc[]={config,halfwords(width,height),halfwords(sw,sh),chunk,
            halfwords(xmit,decode),initialScale,halfwords(inc,dec),first,
            halfwords(nfl,sliceBpg),halfwords(initial,finalOffset),0,3|(12<<5)|(2<<10),
            model,6|(11<<8)|(11<<13)|(3<<20)|(3<<24)};
        if (!write(kDce,common)) return false;
        for (unsigned i=0;i<2;i++) {
            const unsigned b=enc(i);
            for (unsigned j=0;j<14;j++) if (!write(b+0x30+j*4,rc[j])) return false;
            for (unsigned j=0;j<4;j++)
                if (!write(b+0x68+j*4,pack(threshold,j*4,8,4))) return false;
            for (unsigned j=0;j<3;j++)
                if (!write(b+0x78+j*4,pack(minimum,j*5,5,5)) ||
                    !write(b+0x84+j*4,pack(maximum,j*5,5,5)) ||
                    !write(b+0x90+j*4,pack(delta,j*5,6,5))) return false;
            if (!write(b,df) || !write(ctl(i),4+i) || !write(ctl(i)+4,0x3801)) return false;
        }
        return write(kCtl1+kDscActive,kPair);
    }
    bool latched() const {
        for (unsigned i=0;i<used;i++) if (mmioRd(journal[i].off)!=journal[i].expected) return false;
        return mmioRd(kIntf0+kIntfDataHctl)==kDscWindow && mmioRd(kIntf0+kIntfConfig2)==kDscConfig &&
               !mmioRd(kCtl1+kMergeActive) && !mmioRd(kMerge2+kMergeMode);
    }
    // Keep ownership on failure. The parent stops INTF0 before calling
    // this, and does not relinquish CTL1 until the sub-flush completes.
    bool restore() {
        while (used) {
            const auto &r=journal[used-1];
            mmioWr(r.off,r.old);
            if (mmioRd(r.off)!=r.old) return false;
            --used;
        }
        mmioWr(kIntf0+kIntfDataHctl,window);
        mmioWr(kIntf0+kIntfConfig2,cfg2);
        return mmioRd(kIntf0+kIntfDataHctl)==window && mmioRd(kIntf0+kIntfConfig2)==cfg2 &&
               !mmioRd(kCtl1+kDscActive);
    }
} gPair;
uint32_t scanFlush(bool dual) {
    return gPair.owned ? ((fullFlush(true)&~kMergeFlushBit)|kDscFlushBit) : fullFlush(dual);
}
