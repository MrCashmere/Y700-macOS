// SPDX-License-Identifier: LicenseRef-MITNC-1.0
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
    for(unsigned v:{0x110u,0x200u,0x210u}) for(unsigned hub:{1u,2u}) {
        ColdPpm h; h.connectors=2; h.version=v;
        const unsigned computer=3-hub;
        Manager m; uint32_t presence=0;
        auto pass=[&](){
            if(h.c.status_valid)presence=UsbcPresence::next(presence,true,h.c.connected);
            auto o=y700_data_view(&h.c,1,h.now);
            if (!o.valid) {
                CHECK(!o.status_bytes && !sm8750_contract_u32(o.status));
                CHECK(!sm8750_contract_fresh(&h.c,h.now));
            } else if (h.c.connected) {
                CHECK(o.connector==model_mux());
                CHECK(sm8750_contract_u32(o.status)==h.c.status_flags);
            }
            m.pass(o,&presence,h.now);
            CHECK(m.ended==LoanEnd::none || m.ended==LoanEnd::unplug);
            CHECK(!m.rs.failedThisConnection);
        };
        auto drain=[&](bool continuous) {
            for(unsigned i=0;i<800;++i){
                if(!h.pending && h.c.stage==Sm8750ContractIdle && !h.event && !h.c.wanted && !h.c.notify_pending)break;
                h.step(); pass();
                if(continuous)CHECK(m.hosting() && m.clean() && model_mux()==hub);
            }
            CHECK(h.c.status_valid && !h.event && !h.ackErrors && !h.pending && !h.c.quarantined &&
                  h.c.stage==Sm8750ContractIdle && !h.c.wanted && !h.c.notify_pending);
        };
        h.flags[computer]=0x202b0004; drain(false);
        CHECK(!m.hosting() && h.c.connector==computer && h.c.sink);
        const unsigned docks[]={0x40395804u,0x403d0000u,0x402b0800u,0x80395804u};
        for(unsigned cycle=0;cycle<12;++cycle){
            h.flags[hub]=docks[cycle%4];
            h.plug(hub); drain(false); h.now+=1050; pass();
            CHECK(m.hosting() && m.rs.toHost==cycle+1 && model_mux()==hub);
            for(unsigned pc:{0x202d0800u,0x202b0004u,0u,0x40395804u,0x202b0004u}) {
                h.flags[computer]=pc; h.plug(computer); drain(true);
            }
            h.flags[hub]=0;
            if(cycle%3==0) {
                // Confirmed unplug on the owner, then the PC's change in the same ACK.
                h.nextEvent=computer; h.plug(hub);
            } else if(cycle%3==1) {
                // Only the PC bell survived. An expired owner needs a new
                // STATUS. Staleness alone must not end or renew its loan.
                h.now=h.c.updated_ms+SM8750_CONTRACT_FRESH_MS+1; pass();
                CHECK(!m.fresh && m.hosting() && m.clean());
                h.plug(computer);
            } else h.plug(hub);
            drain(false);
            CHECK(!m.hosting() && !m.loan.latched && !m.rs.failedThisConnection);
            CHECK(h.c.connector==computer && h.c.sink && h.c.valid && model_mux()==computer);
            CHECK(m.fresh && m.session.connected && !m.session.host && m.rs.toDevice==cycle+1);
            CHECK(UsbcPresence::detaches(presence)==cycle+1);
        }
    }
    std::printf("Y700 Mac + Dock sessions: %u checks / %u failures\n",checks,failures);
    return failures!=0;
}
