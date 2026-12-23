// SPDX-License-Identifier: BSD-2-Clause-Patent
// Use the upstream PortSession / ControllerLoan for EVERY UCSI transport
// step, not just the final snapshot. Both connectors share one controller.
#include "DataView.h"
int main() {
    for(unsigned v:{0x110u,0x200u,0x210u}) {
        ColdPpm h; h.connectors=2; h.version=v; h.features=0;
        h.finish();
        Manager m;
        uint32_t presence=UsbcPresence::next(0,true,false);
        auto pass=[&](){
            if(h.c.status_valid)presence=UsbcPresence::next(presence,true,h.c.connected);
            m.pass(y700_data_view(&h.c,1,h.now),&presence,h.now);
        };
        pass();
        for (unsigned flags : {0x403d0000u,0x40395804u}) {
            h.flags[1]=flags; h.plug(1); h.finish(); pass();
            h.now+=1050; pass();
            CHECK(m.hosting() && model_mux()==1 && h.c.connector==1);
            auto bell=h.c;
            bell.notify_pending=1;
            CHECK(!sm8750_contract_status_fresh(&bell,h.now));
            auto view=y700_data_view(&bell,1,h.now);
            CHECK(view.valid && view.updated_ms==h.c.updated_ms && bell.notify_pending);
            CHECK(!y700_data_view(&bell,1,bell.updated_ms+15001).valid);
            CHECK(!y700_data_view(&bell,0,h.now).valid);
            bell.quarantined=1; CHECK(!y700_data_view(&bell,1,h.now).valid);
            bell.quarantined=0; bell.connector_event=1;
            CHECK(!y700_data_view(&bell,1,h.now).valid);
            h.flags[1]=0; h.plug(1);
            for (unsigned i=0;i<800;++i) {
                if(!h.pending && h.c.stage==Sm8750ContractIdle && !h.event && !h.c.wanted && !h.c.notify_pending)break;
                h.step();pass();
            }
            CHECK(!h.c.connected && !m.hosting() && m.clean());
        }
        CHECK(UsbcPresence::detaches(presence)==3);
    }
    for(unsigned v:{0x110u,0x200u,0x210u}) {
        ColdPpm h; h.connectors=2; h.version=v;
        Manager m; uint32_t presence=0;
        auto pass=[&](){
            if(h.c.status_valid)presence=UsbcPresence::next(presence,true,h.c.connected);
            auto o=y700_data_view(&h.c,1,h.now);
            m.pass(o,&presence,h.now);
        };
        auto drain=[&](bool continuous) {
            for(unsigned i=0;i<800;++i){
                if(!h.pending && h.c.stage==Sm8750ContractIdle && !h.event && !h.c.wanted && !h.c.notify_pending)break;
                h.step(); pass();
                if(continuous)CHECK(m.hosting() && m.clean() && model_mux()==1);
            }
            CHECK(h.c.status_valid && !h.event && !h.ackErrors && !h.pending && !h.c.quarantined);
        };
        h.flags[2]=0x202b0004; drain(false);
        CHECK(!m.hosting() && h.c.connector==2 && h.c.sink);
        for(unsigned cycle=0;cycle<10;++cycle){
            h.flags[1]=cycle%2 ? 0x40395804u : 0x403d0000u;
            h.plug(1); drain(false); h.now+=1050; pass();
            CHECK(m.hosting() && m.rs.toHost==cycle+1 && model_mux()==1);
            for(unsigned pc:{0x202d0800u,0x202b0004u,0u,0x202b0004u}) {
                h.flags[2]=pc; h.plug(2); drain(true);
            }
            h.flags[1]=0; h.plug(1); drain(false);
            CHECK(!m.hosting() && !m.loan.latched && !m.rs.failedThisConnection);
            CHECK(h.c.connector==2 && h.c.sink && h.c.valid && model_mux()==2);
            CHECK(UsbcPresence::detaches(presence)==cycle+1);
        }
    }
    std::printf("Y700 Mac + Dock sessions: %u checks / %u failures\n",checks,failures);
    return failures!=0;
}
