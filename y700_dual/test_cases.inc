// SPDX-License-Identifier: BSD-2-Clause-Patent
extern "C" unsigned model_mux(void);
int main() {
    const unsigned pc=(1u<<19)|(1u<<29)|(1u<<21);
    const unsigned mouse=(1u<<19)|(1u<<20)|(2u<<29)|(1u<<21);
    for (unsigned ver: {0x110u,0x200u,0x210u}) {
        ColdPpm p; p.version=ver; p.connectors=2; p.flags[2]=mouse; p.finish();
        CHECK(p.c.connector==2 && p.c.connected && !p.c.sink && p.c.seq==1);
        CHECK(model_mux()==2);
        p.flags[2]=0; p.plug(2); p.finish();
        CHECK(!p.c.connected && p.acks==1);
        p.flags[1]=pc; p.plug(1); p.finish();
        CHECK(p.c.connector==1 && p.c.valid && p.c.sink);
        p.flags[2]=mouse; p.plug(2); p.finish();
        CHECK(p.c.connector==1 && p.c.valid && p.c.connected);
        CHECK(model_mux()==1);
        p.flags[1]=0; p.plug(1); p.finish();
        CHECK(p.c.connector==2 && p.c.connected && !p.c.valid && !p.c.pdos && p.acks==4);
        CHECK(model_mux()==2);
        p.flags[2]=0; p.flags[1]=mouse; p.nextEvent=1; p.plug(2); p.finish();
        CHECK(p.c.connector==1 && p.c.connected && p.acks==6);
        CHECK(model_mux()==1);
        p.flags[1]=pc; p.nextEvent=1; p.plug(1); p.finish();
        CHECK(p.c.connector==1 && p.c.valid && p.acks==8);
        p.plug(3); p.step();
        CHECK(!p.c.status_valid && p.c.last_error==SM8750_CONTRACT_CCI);
    }
    for(unsigned stage:{Sm8750ContractStatus, Sm8750ContractPdos0, Sm8750ContractPdos4,
                        Sm8750ContractVerify, Sm8750ContractAck}) {
        ColdPpm p; p.connectors=2; p.flags[1]=pc; p.finish();
        auto seq=p.c.seq;
        sm8750_contract_refresh(&p.c);
        for(int n=0;n<300 && !(p.c.stage==stage && p.pending);n++) p.step();
        CHECK(p.c.stage==stage && p.pending);
        p.flags[2]=mouse; p.plug(2); p.finish();
        CHECK(p.c.seq==seq+1 && p.c.connector==1 && p.c.valid && p.acks==1);
    }
    std::printf("Y700 dual: %u checks / %u failures\n",checks,failures);
    return failures!=0;
}
