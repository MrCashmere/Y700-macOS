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
        auto charger=sm8750_usbc_observe(&q.c,1,1,q.now);
        CHECK(charger.valid && sm8750_contract_u32(charger.status)==(pd_charger & 0x1fffffff));
        CHECK(q.c.mv==9000 && q.c.ma==1600 && q.c.pdos==5);
        q.flags[2]=mouse; q.plug(2); q.finish();
        CHECK(q.c.connector==2 && q.c.connected && !q.c.sink && (q.c.status_flags>>29)==2);
        CHECK(model_mux()==2);
        // Subsequent PD/PPS status event on port 1 must NOT steal GPIO 29 from port 2 peripherals.
        q.plug(1); q.finish();
        CHECK(q.c.connector==2 && q.c.connected && !q.c.sink && model_mux()==2);
        // Unplugging port 2 peripherals restores port 1 PD/PPS contract reporting.
        q.flags[2]=0; q.plug(2); q.finish();
        CHECK(q.c.connector==1 && q.c.connected && q.c.sink && q.c.valid && (q.c.status_flags>>29)==0);

        // No connection notification at boot. Both sockets are populated already.
        ColdPpm cold; cold.version=ver; cold.connectors=2;
        cold.flags[1]=pd_charger; cold.flags[2]=mouse; cold.finish();
        CHECK(cold.c.connector==2 && cold.c.connected && model_mux()==2);
        // A transient USB bit, a second hub, or a PC cannot preempt the active dock.
        for (unsigned other : {pd_charger|(1u<<21), mouse, pc, pd_charger, 0u}) {
            cold.flags[1]=other; cold.plug(1); cold.finish();
            CHECK(cold.c.connector==2 && !cold.c.sink && model_mux()==2);
        }
        cold.flags[1]=pd_charger|(1u<<21); cold.plug(1); cold.finish();
        cold.flags[2]=0; cold.plug(2); cold.finish();
        auto dock=sm8750_usbc_observe(&cold.c,1,1,cold.now);
        CHECK(dock.valid && dock.connector==1 && model_mux()==1 && cold.c.sink);
        CHECK(sm8750_contract_u32(dock.status)==cold.flags[1] && cold.acks==7);

        // A charging-only event must not invalidate the owner's generation,
        // republish old status as fresh, or fetch the other port's source PDOs.
        for (unsigned owner : {1u,2u}) {
            ColdPpm h; h.version=ver; h.connectors=2;
            h.flags[owner]=mouse; h.finish();
            unsigned other=3-owner;
            auto start=h.c;
            for (unsigned k=0;k<8;++k) {
                h.flags[other]=(k%2)?0u:pd_charger;
                auto count=h.commands.size();
                h.plug(other); h.finish();
                CHECK(h.c.generation==start.generation && h.c.seq==start.seq);
                CHECK(h.c.updated_ms==start.updated_ms && h.c.status_flags==start.status_flags);
                CHECK(h.c.connector==owner && h.c.connected && model_mux()==owner);
                CHECK(h.commands.size()==count+2 && h.commands[count]==(0x12u|(other<<16)) &&
                      h.commands.back()==0x30004u && h.acks==k+1);
            }
            h.flags[owner]=0; h.flags[other]=pd_charger;
            h.nextEvent=owner; h.plug(other); h.finish();
            CHECK(h.c.connector==other && h.c.valid && h.c.sink && h.acks==10);
        }

        // On this board a Mac plugged into the short edge is a DFP, not a
        // data-less charger. The long-edge host wins *only* over that device role.
        for (unsigned first : {1u,2u}) for (unsigned dock : {0x40395804u,0x403d5804u,0x80395804u,0x402b0800u}) {
            ColdPpm h; h.version=ver; h.connectors=2;
            unsigned mac=0x202b0004u;
            h.flags[first]=first==1?dock:mac;
            h.finish();
            CHECK(h.c.connector==first && model_mux()==first);
            h.flags[1]=dock; h.flags[2]=mac; h.plug(3-first); h.finish();
            CHECK(h.c.connector==1 && model_mux()==1 && h.c.connected);
            CHECK((h.c.status_flags>>29)==(dock>>29));
            unsigned seq=h.c.seq;
            for (unsigned i=0;i<6;++i) {
                h.flags[2]=(i%2)?mac:0x202d0800u; h.plug(2); h.finish();
                CHECK(h.c.connector==1 && model_mux()==1);
                if(dock&(1u<<20))CHECK(h.c.seq==seq);
            }
            h.flags[1]=0; h.plug(1); h.finish();
            CHECK(h.c.connector==2 && model_mux()==2 && h.c.sink && h.c.valid);
            CHECK((h.c.status_flags>>29)==1 && h.acks==8);
        }
        for (unsigned other : {0x400b0000u,0x000d5004u,0x202b0004u,0u}) {
            ColdPpm h; h.version=ver; h.connectors=2;
            h.flags[2]=0x202b0004; h.finish();
            h.flags[1]=other; h.plug(1); h.finish();
            CHECK(h.c.connector==2 && model_mux()==2);
        }
        // Removal while the other socket is being queried must win.
        ColdPpm late; late.connectors=2; late.flags[1]=mouse; late.finish();
        late.flags[2]=0x202b0004u; late.plug(2);
        late.step(); CHECK(!late.c.status_valid && !late.c.valid);
        late.flags[1]=0; late.nextEvent=1; late.finish();
        CHECK(late.c.connector==2 && late.c.valid && late.acks==2);

        // A single transient UFP indication cannot take over the PC.
        ColdPpm glitch; glitch.version=ver; glitch.connectors=2;
        glitch.flags[2]=0x202b0004; glitch.finish();
        glitch.flags[1]=mouse; glitch.plug(1);
        for(int i=0;i<50 && !glitch.acks;++i)glitch.step();
        CHECK(glitch.acks==1 && model_mux()==2 && !glitch.c.status_valid);
        glitch.flags[1]=0; glitch.finish();
        CHECK(glitch.c.connector==2 && glitch.c.valid && model_mux()==2);

        // A late ACK after the refresh period cannot renew stale host status.
        ColdPpm slow; slow.version=ver; slow.connectors=2;
        slow.flags[1]=mouse; slow.finish(); auto base=slow.c;
        slow.now=base.updated_ms+4950; slow.flags[2]=0x202b0004;
        slow.plug(2); slow.finish();
        CHECK(slow.c.seq>base.seq && slow.c.updated_ms>base.updated_ms && slow.c.connector==1);

        // A malformed sibling reply cannot be ACKed or authorize current.
        ColdPpm bad; bad.version=ver; bad.connectors=2;
        bad.flags[1]=mouse; bad.finish(); bad.statusLength=8; bad.plug(2);
        for(int i=0;i<50 && !bad.c.last_error;++i)bad.step();
        CHECK(!bad.c.status_valid && !bad.c.valid && bad.acks==0 && bad.c.connector==1);
        CHECK(bad.c.last_error==SM8750_CONTRACT_PAYLOAD && model_mux()==1);

        ColdPpm reverse; reverse.version=ver; reverse.connectors=2;
        reverse.flags[1]=mouse; reverse.finish();
        reverse.flags[2]=(pd_charger & 0x1fffffff) | (4u<<29);
        for (int i=0;i<12;++i) {
            reverse.plug(2); reverse.finish();
            CHECK(reverse.c.connector==1 && model_mux()==1 && reverse.acks==unsigned(i+1));
        }
        reverse.flags[1]=0; reverse.plug(1); reverse.finish();
        auto sink=sm8750_usbc_observe(&reverse.c,1,1,reverse.now);
        CHECK(sink.valid && sink.connector==2 && reverse.c.valid && reverse.c.sink);
        CHECK(sm8750_contract_u32(sink.status)==(pd_charger & 0x1fffffff));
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
