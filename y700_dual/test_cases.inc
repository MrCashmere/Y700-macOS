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

        // PD/PPS charger on port 1 (PartnerType=UFP(2), sink, PD opmode=3, PartnerFlags.USB=0)
        // must NOT claim the data mux or publish UFP to Sm8750UsbHost, and port 2 mouse/hub must work.
        const unsigned pd_charger=(1u<<19)|(3u<<16)|(2u<<29); // matches real 0x400b0800 high bits
        ColdPpm q; q.version=ver; q.connectors=2; q.flags[1]=pd_charger; q.finish();
        CHECK(q.c.connector==1 && q.c.connected && q.c.sink && q.c.valid && (q.c.status_flags>>29)==0);
        q.flags[2]=mouse; q.plug(2); q.finish();
        CHECK(q.c.connector==2 && q.c.connected && !q.c.sink && (q.c.status_flags>>29)==2);
        CHECK(model_mux()==2);
        // Subsequent PD/PPS status event on port 1 must NOT steal GPIO 29 from port 2 peripherals.
        q.plug(1); q.finish();
        CHECK(q.c.connector==2 && q.c.connected && !q.c.sink && model_mux()==2);
        // Unplugging port 2 peripherals restores port 1 PD/PPS contract reporting.
        q.flags[2]=0; q.plug(2); q.finish();
        CHECK(q.c.connector==1 && q.c.connected && q.c.sink && q.c.valid && (q.c.status_flags>>29)==0);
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
