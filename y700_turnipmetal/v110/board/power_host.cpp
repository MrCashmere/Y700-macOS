// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Replay the generated FC power codec and the actual connector property publisher.
#include "PowerSourceMap.h"
#include <cstdlib>
#include <map>
#include <string>
#include <cstdio>
#include <cstring>
#include <cassert>
extern "C" int y700_receive(Sm8750ChargeContract*,uint64_t,const uint8_t*,uint32_t);
extern "C" void y700_port_status(unsigned,unsigned) {}
#include "ppm.inc"
using namespace erhaipower;
static unsigned checks, failures;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; printf("FAIL %s\n",#x); } } while (0)
static struct { Sm8750ChargeContract contract; PbmState battery; } session;
struct Sink {
    std::map<std::string,uint64_t> v;
    void removeProperty(const char *key) {v.erase(key);}
    void setProperty(const char *key,const void *,unsigned n) {v[key]=n;}
    uint64_t at(const char *key) const {return v.at(key);}
    bool has(const char *key) const {return v.count(key);}
} properties;
static struct {Sink *service=&properties;} runtime;
static void flag(const char *key,bool v) {properties.v[key]=v;}
static void number(const char *key,uint64_t v,unsigned=32) {properties.v[key]=v;}
#include "published.inc"
static void put(PbmState &b,int f,int value) {b.valid |= pagani_bm_bit(f); b.value[f]=value;}
int main(int argc,char **argv) {
    assert(argc==4);
    const unsigned port=std::strtoul(argv[1],nullptr,10);
    const unsigned version=std::strtoul(argv[2],nullptr,10);
    const std::string mode=argv[3];
    const bool swap=mode=="source-swap";
    const bool source=mode=="source"||swap,pd=mode!="nonpd",known=mode=="sink"||mode=="pps",bad=mode=="bad";
    Ppm p; p.version=version; p.c.connector=port; p.connectorCount=port;
    p.status=(1u<<19)|(pd?3u<<16:1u<<16)|(1u<<21)|(2u<<29)|(source&&!swap?(1u<<20):0);
    if((source&&!swap)||bad||!pd) p.rdo=0;
    if(mode=="pps") p.rdo=ppsRdo(3,9000,1600);
    p.complete();
    if(swap) {
        CHECK(p.c.valid && p.c.sink && p.c.pdos);
        session.contract=p.c;
        // Actual publisher creates the known sink's rating before the role changes.
        // Publish the PBM voltage for the matching connector as staged FC requires.
        auto &b=session.battery;
        put(b,port==1?PbmUsbOnline:PbmWlsOnline,1);
        put(b,port==1?PbmUsbVoltage:PbmWlsVoltage,9000000);
        connector(p.now);
        CHECK(properties.at("AdapterContractKnown")==1);
        CHECK(properties.has("ContractMillivolts")&&properties.has("SourcePDOs"));
        auto generation=p.c.generation,seq=p.c.seq;
        p.status|=1u<<20;
        // Partner RDO may remain in fresh status; it cannot be an input grant.
        p.snapshots=0;
        sm8750_contract_refresh(&p.c);p.complete();
        CHECK(p.c.generation==generation+1&&p.c.seq==seq+1);
    }
    CHECK(p.snapshots==1); CHECK(p.c.connected && p.c.status_valid && p.c.connector==port);
    CHECK(bool(p.c.sink)==!source); CHECK(bool(p.c.pd)==pd); CHECK(bool(p.c.valid)==known);
    CHECK(p.c.last_error==(bad?SM8750_CONTRACT_RDO:SM8750_CONTRACT_OK));
    CHECK(p.c.mv==(known?9000:0)&&p.c.ma==(known?1600:0));
    CHECK(!p.c.quarantined); CHECK(sm8750_contract_status_fresh(&p.c,p.now));
    PbmState b{}; put(b,PbmCapacity,4800);put(b,PbmPresent,1);put(b,PbmStatus,1);
    put(b,PbmVoltage,4000000);put(b,PbmTemperature,3200);put(b,PbmCurrent,-1000000);
    put(b,PbmChargeCounter,4000000);put(b,PbmFull,8000000);put(b,PbmDesign,8000000);
    if(port==1) {put(b,PbmUsbOnline,1);put(b,PbmUsbVoltage,9000000);put(b,PbmUsbCurrent,900000);put(b,PbmUsbCurrentMax,2000000);}
    else {put(b,PbmWlsOnline,1);put(b,PbmWlsVoltage,9000000);put(b,PbmWlsCurrent,900000);put(b,PbmWlsCurrentMax,2000000);}
    session.contract=p.c; session.battery=b;
    connector(p.now);
    CHECK(properties.at("UCSIError")==unsigned(bad?SM8750_CONTRACT_RDO:SM8750_CONTRACT_OK));
    CHECK(properties.at("ConnectorStatusKnown")==1);CHECK(properties.at("AdapterContractKnown")==known);
    CHECK(properties.at("USBConnected")==1);CHECK(properties.at("USBSink")==!source);
    CHECK(properties.has("ContractMillivolts")==known);CHECK(properties.has("ContractMilliamps")==known);
    auto input=y700Input(b,p.c,p.now);
    CHECK(input.online==!source);CHECK(input.contractKnown==known);CHECK(input.port==(source?0:port));
    // A source port is not our sink even when its PBM online fields lag.
    if(source) {CHECK(!properties.has("SourcePDOs"));CHECK(!input.mv&&!input.ma);}
    // Expiry still withholds stale negotiated voltage/current; no extension.
    connector(p.c.updated_ms+SM8750_CONTRACT_FRESH_MS+1);
    CHECK(properties.at("ConnectorStatusKnown")==0);
    CHECK(properties.at("AdapterContractKnown")==0);
    CHECK(!properties.has("ContractMillivolts")&&!properties.has("ContractMilliamps"));
    sm8750_contract_refresh(&p.c);
    uint8_t out[SM8750_CONTRACT_REQUEST_MAX]={};
    auto n=sm8750_contract_next(&p.c,p.now,out);
    CHECK(n>0);
    CHECK(sm8750_contract_u32(out+8)==unsigned(bad?SM8750_CONTRACT_READ:SM8750_CONTRACT_WRITE));
    // For a malformed sink never make the report look healthy or allow a PDO.
    CHECK(sm8750_contract_u32(out+8)==SM8750_CONTRACT_READ ||
          (sm8750_contract_u32(out+8)==SM8750_CONTRACT_WRITE && (sm8750_contract_u32(out+20)&255)==0x12));
    printf("checks=%u failures=%u\n",checks,failures);
    return failures?1:0;
}
