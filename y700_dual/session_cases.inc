// SPDX-License-Identifier: BSD-2-Clause-Patent
// Use the upstream PortSession / ControllerLoan for EVERY UCSI transport
// step, not just the final snapshot. Both connectors share one controller.
int main() {
    for(unsigned v:{0x110u,0x200u,0x210u}) {
        ColdPpm h; h.connectors=2; h.version=v;
        Manager m; uint32_t presence=0;
        auto pass=[&](){
            presence=UsbcPresence::next(presence,h.c.status_valid,h.c.connected);
            auto o=sm8750_usbc_observe(&h.c,1,1,h.now);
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
            h.flags[1]=cycle%2 ? 0x40395804u : 0x403d5804u;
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
