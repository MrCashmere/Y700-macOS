# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Shared unmodified cold fixture and two-port PPM wire model."""
from overlay import SRC, change

cold = (SRC/'tests/contract_init_host.cpp').read_text()
cold = cold.replace('sm8750_contract_receive(', 'y700_receive(')
cold = change(cold,'struct ColdPpm {','extern "C" int y700_receive(Sm8750ChargeContract *,uint64_t,const uint8_t *,uint32_t);\nstruct ColdPpm {')

dual=cold.split('static bool saw(')[0]
dual=change(dual,'struct ColdPpm {','''struct ColdPpm {
    unsigned event=0, nextEvent=0, statusID=0, acks=0;
    uint32_t flags[3]={0,0,0};
    void plug(unsigned id) { event=id; indication(); }
    void finish() {
        for (unsigned i=0;i<800;i++) {
            if (!pending && c.stage==Sm8750ContractIdle && !event && !c.wanted && !c.notify_pending) break;
            step();
        }
        CHECK(!pending && !event && !c.quarantined && !c.last_error && c.status_valid && !ackErrors);
    }''')
dual=change(dual,'cci = 1u<<29;', '''if (pending & (1u<<16)) {
                CHECK(event && event==statusID);
                event=nextEvent; nextEvent=0; ++acks;
            }
            cci = 1u<<29;''')
dual=change(dual,'cci = 1u<<31 | statusLength<<8;', '''statusID=(pending>>16)&127;
            CHECK(statusID==1 || statusID==2);
            statusFlags=flags[statusID];
            pd=(statusID==1 || ((statusFlags>>16)&7)==3) && (statusFlags & (1u<<19)) && !(statusFlags & (1u<<20)) && features;
            cci = 1u<<31 | statusLength<<8;''')
dual=change(dual,'CHECK(pd && (features&16)', 'CHECK(((pending>>16)&127)==statusID && pd && (features&16)')
dual=change(dual,'sm8750_contract_put32(out+16, cci);','sm8750_contract_put32(out+16, cci | (event<<1));')
