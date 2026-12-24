// SPDX-License-Identifier: BSD-2-Clause-Patent
// Exercise the actual upstream role switch with the boot values observed on this Y700.
#define main upstream_xhci_main
#include "tests/xhcihost_host.cpp"
#undef main
#include "Y700Qmp.h"
#include <cassert>

int main() {
    for (bool keep : {true,false}) {
        Model m;
        TestHal h{m};
        m.qsGeneral=0x0d;
        HostPolicy policy;
        policy.utmiAsPipe=keep;
        auto sw=hostSwitch(h,policy);
        assert(sw.ok && !sw.utmiSelected && utmiAsPipeBits(sw.now.qsGeneral));
        assert(backToDevice(h,sw,policy).ok);
    }
    struct Clock {
        TestHal &h;
        bool exclusiveClockAccess(){return h.glueClocked() && (h.m.dsts&kDstsDevCtrlHlt);}
        uint32_t general(){return h.rd(kQscratch+kQsGeneralCfg);}
        bool setGeneral(uint32_t v){
            unsigned words=0,glue=0;
            return glueStore(h,kQsGeneralCfg,v,words,glue);
        }
        void delayUs(unsigned us){h.delayUs(us);}
        bool utmiRunning(){return true;}
    };
    Model m;
    m.qsGeneral=0x0d;
    m.dctl=0;
    m.dsts=kDstsDevCtrlHlt;
    TestHal h{m};
    Clock c{h};
    y700::SavedClock saved{m.qsGeneral & y700::selectMask,true};
    assert(y700::switchClock(c,0) && m.qsGeneral==4);
    HostPolicy p; p.utmiAsPipe=false;
    const auto sw=hostSwitch(h,p);
    assert(sw.ok && !sw.utmiSelected && sw.now.qsGeneral==4);
    assert(backToDevice(h,sw,p).ok);
    assert(y700::restore(c,saved) && m.qsGeneral==0x0d);
    std::puts("Y700: real hostSwitch retains 0x0d with either policy; gated test 0x0d -> 0x04 -> 0x0d passed");
}
