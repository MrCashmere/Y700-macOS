// SPDX-License-Identifier: GPL-2.0-only
void resetDpu() {
    using namespace sm8750dpout;
    static_assert(kMdp+kDce==0x0ae83000);
    assert(!gPair.owned && !gTouched && !gStarted && !gPair.used);
    for (auto &v:regs) v=0;
    reg(ctl(0))=reg(ctl(1))=15;
    reg(enc(1)+0x68)=0x1234;
    reg(kCtlBase+kDscActive)=3; // the panel already owns a different pair
    reg(kIntf0+kIntfConfig2)=0x10;
    reg(kIntf0+kIntfDataHctl)=0x1122;
    stuckStop=false;
}
void blockStop(bool block) {sm8750dpout::stuckStop=block;}
void reservePanel() {
    lab.busy=true;
    sm8750dpout::reg(sm8750dpout::kCtlBase+0xe8)=0x13;
}
void verifyDpu(bool compressed) {
    using namespace sm8750dpout;
    assert(gPair.owned==compressed && reg(kCtlBase+kDscActive)==(lab.busy?0x13u:3u));
    if (compressed) {
        assert(gStarted && reg(kCtl1+0xe8)==0x30 && reg(kCtl1+0x104)==0x30);
        assert((lastFlush&(3<<22))==(1<<22) && !reg(kCtl1+kMergeActive));
        assert(reg(kIntf0+kIntfConfig2)==0x1011);
        assert(reg(kIntf0+kIntfDataHctl)==(506u<<16|80));
        for (unsigned i=0;i<2;i++) {
            assert(reg(ctl(i))==4+i && reg(ctl(i)+4)==0x3801);
            assert(reg(enc(i)+0x34)==(1440u<<16|2560) && reg(enc(i)+0x38)==(16u<<16|640));
            assert(reg(enc(i)+0x3c)==640 && reg(enc(i)+0x68)==0x382a1c0e);
        }
    } else {
        assert(!reg(kCtl1+kDscActive) && !gPair.used && !reg(kDce));
        assert(reg(ctl(0))==15 && reg(ctl(1))==15 && reg(enc(1)+0x68)==0x1234);
    }
}
