// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Real ErhaiPower receive/dequeue, generated dual.c and FSA owner. No hardware.
#include "PanReconnect.h"
#include "ChargeContract.h"
#include "PortEvents.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>

extern "C" int y700_receive(Sm8750ChargeContract *,uint64_t,const uint8_t *,uint32_t);
extern "C" int y700_dp_snapshot(Sm8750PortEvent *);
extern "C" void y700_port_status(unsigned,unsigned);
extern "C" int y700_dp_attached();
extern "C" unsigned y700_audio_mask;
extern "C" int y700_accessory_switch(unsigned,unsigned) {return 1;}
extern "C" int y700_accessory_poll(unsigned,unsigned) {return 1;}
extern "C" void *IOLockAlloc() {static int lock; return &lock;}
extern "C" void IOLockFree(void *) {}
extern "C" void IOLockLock(void *) {}
extern "C" void IOLockUnlock(void *) {}
using IOService=void;
using IOLock=void;
constexpr unsigned pdUp=0x1fffffff, PBM_OWNER=0x800a, kPenHboostOwner=0x800e;
static uint32_t pbat_le32(const uint8_t *p) {return usbc_pan_read(p);}
static void signal() {}
static unsigned pdGeneration=31;
extern "C" uint32_t sm8750_qrtr_charger_pd(uint32_t *g) {*g=pdGeneration; return pdUp;}
#define link channelLink
#include "inbox.inc"
#undef link
static struct {
    UsbcPanState port;
    y700pan::Reconnect pan;
    y700pan::Wire wire;
    Sm8750ChargeContract contract;
    uint32_t epoch=22,pd=31;
    uint64_t refresh=0;
    bool ready=true;
} session;
static unsigned attempts, command, connector, wakes, queueUsed;
static bool refuse;
extern "C" void sm8750_adsp_wake() {++wakes;}
extern "C" int sm8750_adsp_send(Sm8750AdspChannel *, const void *data, uint32_t n) {
    const auto *bytes=static_cast<const uint8_t *>(data);
    assert(n==24 && usbc_pan_read(bytes)==USBC_PAN_OWNER && usbc_pan_read(bytes+8)==0x15);
    ++attempts;
    command=usbc_pan_read(bytes+12);
    connector=usbc_pan_read(bytes+16);
    return refuse || queueUsed>=16;
}
extern "C" int sm8750_adsp_send_keep(Sm8750AdspChannel *ch, const void *data, uint32_t n, uint32_t keep) {
    assert(keep==3);
    return sm8750_adsp_send(ch,data,n) || queueUsed+keep>=16;
}
static void IOLog(const char *,...) {}
static void dispatchPen(const Frame &) {assert(false);}
#include "dispatch.inc"
static void incoming(const uint8_t *bytes,unsigned size,uint64_t now,unsigned epoch=22,unsigned pd=31) {
    Frame f{};
    f.size=size; f.epoch=epoch; f.pd=pd;
    memcpy(f.bytes,bytes,size);
    dispatch(f,now);
}
static void pump(uint64_t now) {
    auto &s=session;
    uint8_t bytes[SM8750_CONTRACT_REQUEST_MAX]{};
#include "pump.inc"
}
static uint64_t relinkAt, clockMs;
static unsigned relinks;
static uint64_t uptimeMs() {return clockMs;}
constexpr unsigned ERHAI_UCSI_CONNECTOR=1;
static void relink(bool ready=true) {
#include "relink.inc"
}
static void wake(bool ready=true) {
    auto &c=session.contract;
    const auto wokeAt=clockMs;
#include "wake.inc"
}

static uint8_t pan[32]={12,128,0,0,2,0,0,0,0x16,0,1,0xff,0,1,3,0,0,0,1,0xff,0x44};
static unsigned errors;
static void expect(bool ok,const char *msg) {
    if(!ok) {++errors; std::printf("FAIL %s\n",msg);}
}

static void inbox() {
    portEvents=true;
    runtime.up=true;
    runtime.epoch=22;
    uint8_t ordinary[12]{10,128},reply[12]{12,128,0,0,1,0,0,0,0x15};
    for(unsigned round=0;round<65;++round) {
        UsbcPanState state{1,0,0,0};
        uint8_t request[24]{};
        assert(usbc_pan_next(&state,request)==24);
        const auto lost=runtime.dropped;
        for(unsigned i=0;i<32;++i) {
            ordinary[8]=i;
            receive(nullptr,ordinary,12);
        }
        receive(nullptr,ordinary,12);
        for(unsigned i=0;i<3;++i) {
            pan[12]=i;
            receive(nullptr,pan,32);
        }
        receive(nullptr,pan,32);
        receive(nullptr,reply,12);
        if(runtime.count!=36 || runtime.dropped!=lost+2) {
            expect(false,"full inbox discarded PAN notification or outstanding reply");
            break;
        }
        unsigned index=0;
        while(runtime.count) {
            Frame packet;
#include "dequeue.inc"
            assert(packet.pd==31 && packet.epoch==22);
            if(index<32) assert(packet.size==12 && packet.bytes[8]==index);
            else {
                if(index<35) assert(packet.size==32 && packet.bytes[12]==index-32);
                usbc_pan_receive(&state,packet.bytes,packet.size);
            }
            ++index;
        }
        assert(index==36 && !state.in_flight && state.pending==3);
        for(unsigned i=0;i<3;++i) {
            assert(usbc_pan_next(&state,request)==24 && usbc_pan_read(request+16)==i);
            usbc_pan_receive(&state,reply,12);
        }
        assert(!state.in_flight && !state.pending);
    }
    // The reply can arrive before the notifications. Once the worker
    // consumes an ordinary frame, UCSI can immediately use that slot.
    for(unsigned i=0;i<32;++i) receive(nullptr,ordinary,12);
    receive(nullptr,reply,12);
    for(unsigned i : {1u,2u,0u}) {
        pan[12]=i;
        receive(nullptr,pan,32);
    }
    expect(runtime.count==36,"response first stole the long-edge notification slot");
    Frame packet;
#include "dequeue.inc"
    assert(packet.size==12);
    uint8_t ucsi[12]{11,128,0,0,1,0,0,0,0x11};
    receive(nullptr,ucsi,12);
    expect(runtime.count==36 && runtime.inbox[(runtime.head+35)%slots].bytes[0]==11,
           "PAN occupied the ordinary slot freed by dequeue");
    runtime.count=0;
    for(unsigned i=0;i<32;++i) receive(nullptr,ordinary,12);
    for(unsigned i : {1u,1u,1u,2u,0u}) {
        pan[12]=i;
        receive(nullptr,pan,32);
    }
    receive(nullptr,reply,12);
    expect(runtime.count==36 && runtime.inbox[(runtime.head+34)%slots].bytes[12]==0,
           "repeated short-edge PAN consumed the long-edge reservation");
    runtime.count=0;
    // Replay the observed long-edge order at saturation. A preliminary
    // HPD-low must neither replace nor crowd out the final HPD-high.
    uint8_t status[64]{11,128,0,0,1,0,0,0,0x11,0,0,0,0x10,1};
    uint8_t notify[24]{11,128,0,0,2,0,0,0,0x13};
    for(unsigned i=0;i<32;++i) receive(nullptr,ordinary,12);
    pan[20]=4; receive(nullptr,pan,32);
    receive(nullptr,status,sizeof status);
    pan[20]=0x44; receive(nullptr,pan,32);
    expect(runtime.count==35,"preliminary HPD-low starved the UCSI status or HPD-high");
    runtime.count=0;
    static_assert(slots==40);
    unsigned order[]={0,1,2,3,3,4,5,6};
    do {
        for(unsigned head=0;head<slots;++head) {
            runtime.head=head;
            for(unsigned i=0;i<32;++i) receive(nullptr,ordinary,12);
            for(unsigned id : order) {
                if(id==3) receive(nullptr,reply,12);
                else if(id==5) receive(nullptr,status,sizeof status);
                else if(id==6) receive(nullptr,notify,sizeof notify);
                else {
                    pan[12]=id==4 ? 0 : id;
                    pan[20]=id==4 ? 4 : 0x44;
                    receive(nullptr,pan,32);
                }
            }
            assert(runtime.count==slots);
            for(unsigned i=0;i<8;++i) {
                const auto &f=runtime.inbox[(head+32+i)%slots];
                if(order[i]==3) assert(f.size==12 && f.bytes[8]==0x15);
                else if(order[i]==4) assert(f.size==32 && f.bytes[12]==0 && f.bytes[20]==4);
                else if(order[i]==5) assert(f.size==64 && f.bytes[8]==0x11);
                else if(order[i]==6) assert(f.size==24 && f.bytes[8]==0x13);
                else assert(f.size==32 && f.bytes[12]==order[i]);
            }
            runtime.count=0;
        }
    } while(std::next_permutation(order,order+8));
    pan[12]=0;
    pan[20]=0x44;
}

static int readReply(Sm8750ChargeContract &c,unsigned stage,unsigned flags,uint64_t now=100,unsigned changeBits=0) {
    uint8_t wire[544]={11,128,0,0,1,0,0,0,0x11};
    wire[12]=uint8_t(c.version);
    wire[13]=uint8_t(c.version>>8);
    c.stage=stage;
    c.in_flight=SM8750_CONTRACT_READ;
    if(stage!=Sm8750ContractProbe) {
        sm8750_contract_put32(wire+16,(1u<<31)|(9u<<8)|changeBits);
        sm8750_contract_put32(wire+28,flags);
    }
    Frame f{};
    f.size=c.version<0x200 ? 64 : 544;
    memcpy(f.bytes,wire,f.size);
#include "route.inc"
    return change;
}
static void ordering() {
    for (unsigned version : {0x110u,0x200u,0x210u}) {
        Sm8750ChargeContract c{};
        sm8750_contract_init(&c);
        sm8750_contract_link(&c,1);
        c.version=version;
        y700_port_status(1,0);
        Sm8750PortEvent old{},seen{};
        sm8750_port_publish(pan,32);
        assert(y700_dp_snapshot(&old)==1 && !y700_dp_attached());
        assert(readReply(c,Sm8750ContractProbe,0)==1);
        c.initialized=1;
        assert(readReply(c,Sm8750ContractStatus,1u<<19)==1);
        expect(y700_dp_snapshot(&seen)==1 && seen.sequence==old.sequence && y700_dp_attached(),
               "probe cleared earlier PAN in same session");
        for(unsigned flags : {0u,(1u<<19)|(6u<<29)}) {
            sm8750_port_publish(pan,32);
            assert(readReply(c,Sm8750ContractStatus,1u<<19)==1);
            assert(y700_dp_attached());
            assert(readReply(c,Sm8750ContractVerify,flags)<0);
            expect(!y700_dp_attached() && !y700_dp_snapshot(&seen),"verify missed disconnect or audio accessory");
            expect(!(y700_audio_mask & 2),"failed verify enabled an analog accessory");
            y700_port_status(1,0);
            assert(readReply(c,Sm8750ContractVerify,1u<<19)==1);
            assert(!y700_dp_attached());
        }
    }
}
static void subscription() {
    session={};
    y700_port_status(1,0);
    Sm8750ChargeContract c{};
    sm8750_contract_init(&c);
    sm8750_contract_link(&c,1);
    c.version=0x110; c.initialized=1;
    auto status=[&](bool up) {
        assert(readReply(c,Sm8750ContractStatus,up?0x807b0800u:0)==1);
        assert(bool(y700_dp_attached())==up);
    };
    auto &port=session.port;
    uint8_t reply[12]{12,128,0,0,1,0,0,0,0x15};
    Sm8750PortEvent seen{};
    // A PC or charger alone must not trigger a PAN resubscription.
    for(unsigned flags : {0x202b0804u, 0x400b0000u}) {
        assert(readReply(c,Sm8750ContractStatus,flags)==1);
        pump(100000);
        assert(!attempts && y700_dp_attached() && !y700_dp_alt_mode());
        status(false);
    }
    status(true);
    pump(99); pump(1099);
    assert(!attempts);
    pump(1100);
    assert(attempts==1 && command==0x10 && port.in_flight);
    pump(150000);
    assert(attempts==1 && port.in_flight);
    usbc_pan_receive(&port,reply,12);
    status(true);
    pump(160000);
    assert(attempts==1 && !port.in_flight && !y700_dp_snapshot(&seen));

    status(false); status(true);
    pan[12]=1;
    usbc_pan_receive(&port,pan,32);
    sm8750_port_publish(pan,32);
    pan[12]=0;
    refuse=true;
    pump(1100);
    assert(attempts==2 && command==0x11 && connector==1 && port.pending==1 && !port.in_flight);
    refuse=false;
    pump(1101); pump(90000);
    assert(attempts==3 && command==0x11 && port.in_flight);
    usbc_pan_receive(&port,reply,12);
    pump(90001);
    assert(attempts==4 && command==0x10 && port.in_flight);
    sm8750_port_publish(pan,32);
    session.pan.relink=true;
    relink();
    assert(!y700_dp_attached() && !y700_dp_snapshot(&seen) && port.in_flight);
    sm8750_port_publish(pan,32);
    relink();
    assert(y700_dp_snapshot(&seen)==1);
    usbc_pan_receive(&port,reply,12);
    status(true); pump(10000);
    assert(attempts==4);

    status(false); status(true);
    refuse=true;
    pump(1100);
    assert(attempts==5 && command==0x10 && !port.in_flight && !port.enable);
    status(false);
    refuse=false;
    pump(1101);
    assert(attempts==5);
    port.enable=1;
    status(true);
    refuse=true;
    pump(1102);
    assert(attempts==6 && port.enable && !port.in_flight);
    refuse=false;
    pump(1103);
    assert(attempts==7 && port.in_flight && !port.enable);
    usbc_pan_receive(&port,reply,12);
    sm8750_port_publish(pan,32);
    pump(14000);
    assert(attempts==7);

    // The USB-only part of a dock can be reported first. A late Alt Mode
    // indication starts the grace period. An unplug cancels it immediately.
    status(false);
    assert(readReply(c,Sm8750ContractStatus,0x803b0004u)==1);
    pump(1100);
    assert(attempts==7 && !session.pan.armed);
    status(true);
    assert(session.pan.armed);
    status(false);
    pump(1200);
    assert(attempts==7 && !session.pan.armed);
}
static void missingHigh() {
    uint8_t reply[12]{12,128,0,0,1,0,0,0,0x15};
    uint8_t early[32];
    for (unsigned variant=0;variant<6;++variant) {
        memcpy(early,pan,sizeof early);
        if(variant==0) {early[14]=2; early[20]=5;} // E pin, HPD low
        if(variant==1) {early[10]=early[11]=early[18]=early[19]=0; early[14]=1;} // USB only
        if(variant==2) early[13]=0xff; // orientation unknown
        if(variant==3) early[20]=0x45; // pin/mux mismatch
        if(variant==4) early[18]=0; // conflicting SVID copies
        if(variant==5) early[14]=0; // safe state
        session={};
        attempts=0;
        y700_port_status(1,0);
        Sm8750ChargeContract c{};
        sm8750_contract_init(&c);
        sm8750_contract_link(&c,1);
        c.version=0x110; c.initialized=1;
        auto &port=session.port;
        // Process and ACK the first notification before losing the final one.
        usbc_pan_receive(&port,early,32);
        sm8750_port_publish(early,32);
        assert(readReply(c,Sm8750ContractStatus,0x807b0800u)==1);
        pump(100);
        assert(attempts==1 && command==0x11 && port.in_flight);
        usbc_pan_receive(&port,reply,12);
        pump(1099);
        assert(attempts==1);
        pump(1100);
        expect(attempts==2 && command==0x10 && port.in_flight,"non-display PAN cancelled missing HPD-high recovery");
        Sm8750PortEvent snapshot{};
        assert(y700_dp_snapshot(&snapshot)==1 && !memcmp(snapshot.data,early,32));
    }
}
static void recoveryBudget() {
    uint8_t reply[12]{12,128,0,0,1,0,0,0,0x15};
    for(unsigned pin : {3u,4u,5u,6u}) for(unsigned kind=0;kind<4;++kind) {
        session={}; attempts=0;
        auto &port=session.port;
        y700_port_status(1,0);
        y700_port_status(1,0x807b0800u);
        pan[14]=pin%2 ? 2 : 3;
        pan[20]=0x40|pin;
        sm8750_port_publish(pan,32);
        pump(0); pump(5000);
        assert(!attempts && !session.pan.armed);
        // The dock stays connected. No new UCSI attach edge follows HPD-low.
        pan[20]=pin;
        sm8750_port_publish(pan,kind==3 ? 16 : 32);
        pump(5100);
        sm8750_port_publish(pan,32);
        pump(6099);
        assert(!attempts);
        refuse=kind==2;
        pump(6100);
        assert(attempts==1 && command==0x10 && bool(port.in_flight)==!refuse);
        refuse=false;
        if(kind==0) {
            // A permanently missing response cannot release the wire.
            for(unsigned i=1;i<100;++i) pump(6100+i*60000);
            assert(attempts==1 && port.in_flight);
            continue;
        }
        if(port.in_flight) usbc_pan_receive(&port,reply,12);
        pump(6200);
        pump(9199);
        assert(attempts==1);
        if(kind==1) {
            pan[20]|=0x40;
            sm8750_port_publish(pan,32);
            pump(9200);
            assert(attempts==1 && !session.pan.armed);
            continue;
        }
        pump(9200);
        assert(attempts==2 && command==0x10 && port.in_flight);
        usbc_pan_receive(&port,reply,12);
        for(unsigned i=1;i<12;++i) {
            y700_port_status(1,i%2 ? 0x803b0004u : 0x807b0800u);
            pump(9200+i*60000);
        }
        assert(attempts==2 && !port.in_flight && !session.pan.armed);
    }
    pan[14]=3; pan[20]=0x44;
}
static void timedRecovery() {
    session={}; attempts=0;
    auto &c=session.contract;
    sm8750_contract_init(&c);
    sm8750_contract_link(&c,1);
    y700_port_status(1,0);
    y700_port_status(1,0x807b0800u);
    pump(0);
    c.quarantined=1;
    pump(1200);
    assert(!attempts);
    // Mandatory PAN ACKs must continue during UCSI quarantine.
    usbc_pan_receive(&session.port,pan,32);
    sm8750_port_publish(pan,32);
    pump(1300);
    assert(attempts==1 && command==0x11 && session.port.in_flight);
    Sm8750PortEvent snapshot{};
    clockMs=29999; relinkAt=30000;
    relink();
    assert(!relinks && y700_dp_snapshot(&snapshot)==1);
    clockMs=30000;
    relink(false);
    assert(!relinks && c.quarantined);
    relink();
    assert(relinks==1 && !relinkAt && !y700_dp_snapshot(&snapshot) && !y700_dp_attached());
    assert(!c.quarantined && !c.in_flight && session.port.in_flight);
    uint8_t late[64]{11,128,0,0,1,0,0,0,0x11,0,0,0,0x10,1};
    assert(!y700_receive(&c,clockMs,late,sizeof late));
    sm8750_port_publish(pan,32);
    relink();
    assert(relinks==1 && y700_dp_snapshot(&snapshot)==1);
    c.quarantined=1;
    relinkAt=60000;
    wake();
    assert(!relinkAt && !c.quarantined && session.pan.relink);
    relink();
    assert(!y700_dp_snapshot(&snapshot) && session.port.in_flight);
}
static void startMissingReply(unsigned version=0x110) {
    session={}; attempts=wakes=queueUsed=0;
    refuse=false;
    auto &c=session.contract;
    sm8750_contract_init(&c);
    sm8750_contract_link(&c,1);
    c.version=version; c.initialized=1;
    y700_port_status(1,0);
    assert(readReply(c,Sm8750ContractStatus,0x807b0800u)==1);
    pump(1100);
    assert(attempts==1 && session.port.in_flight);
    c.stage=Sm8750ContractIdle; c.wire=0; c.wanted=0;
}
static void confirmCurrent(unsigned now) {
    // Exercise the codec's actual GET_CONNECTOR_STATUS, transport response
    // and mailbox read. No fabricated command or send timestamps.
    auto &c=session.contract;
    uint8_t commandBytes[SM8750_CONTRACT_REQUEST_MAX]{};
    assert(c.wanted && !c.in_flight && c.stage==Sm8750ContractIdle);
    assert(sm8750_contract_next(&c,now,commandBytes)==(c.version<0x200 ? 64u : 544u));
    assert(c.stage==Sm8750ContractStatus);
    assert((c.command&0xff)==0x12 && c.connector==1);
    uint8_t transport[16]{11,128,0,0,1,0,0,0,0x12};
    assert(y700_receive(&c,now+1,transport,16)==1);
    assert(sm8750_contract_next(&c,now+2,commandBytes)==12 && c.in_flight==SM8750_CONTRACT_READ);
    assert(readReply(c,Sm8750ContractStatus,0x807b0800u,now+3)==1);
}
static void blockedChannel() {
    startMissingReply();
    // HPD-low needs its own ACK before the firmware can deliver HPD-high.
    pan[20]=4;
    incoming(pan,32,1200);
    pump(2599);
    assert(!wakes && attempts==1);
    pump(2600); pump(4099);
    assert(wakes==1 && !session.wire.probe && attempts==1);
    pump(4100);
    confirmCurrent(4150);
    pump(4250);
    expect(attempts==2 && command==0x11 && !session.port.pending && session.port.in_flight==2,
           "a missing enable reply blocked a real HPD-low ACK despite fresh UCSI progress");
    pan[20]=0x44;
    // Real video reports are published immediately despite both missing
    // replies. No third request, even after wake, until a real reply.
    incoming(pan,32,4300);
    Sm8750PortEvent live{};
    assert(y700_dp_snapshot(&live)==1 && y700pan::displayReady(live.data,live.length));
    assert(session.port.pending==1);
    for(unsigned i=0;i<50;++i) pump(5000+i*1000);
    assert(wakes==2 && attempts==2 && session.port.in_flight==2);
    uint8_t reply[12]{12,128,0,0,1,0,0,0,0x15};
    incoming(reply,12,55000,21);
    incoming(reply,12,55000,22,30);
    incoming(reply,11,55000);
    assert(session.port.in_flight==2);
    incoming(reply,12,55001);
    pump(55002);
    assert(session.port.in_flight==1 && session.port.pending==1 && attempts==2);
    session.pan.relink=true;
    relink();
    pump(60000);
    assert(session.port.in_flight==1 && session.port.pending==1 && attempts==2);
    incoming(reply,12,60001);
    pump(60002);
    assert(attempts==3 && command==0x11 && connector==0 && !session.port.pending);
    incoming(reply,12,60003);
    assert(!session.port.in_flight);
}
static void recoveryControls() {
    uint8_t reply[12]{12,128,0,0,1,0,0,0,0x15};
    startMissingReply();
    pump(2600);
    incoming(reply,12,2650);
    pump(2651);
    assert(!session.port.in_flight && attempts==1 && wakes==1);
    for(unsigned variant=0;variant<12;++variant) {
        startMissingReply();
        auto &c=session.contract;
        pump(2600); pump(4100);
        assert(session.wire.probe && c.wanted);
        c.wire=2;
        if(variant!=8) ++c.writes; // timestamps alone may have been shifted over sleep
        c.command_ms=variant==0 ? 4099 : 4101;
        c.sent_ms=4120;
        if(variant==1) c.connector=2;
        c.command=variant==9 ? 0x20012 : 0x10012;
        if(variant==10) c.wire=0;
        unsigned flags=variant==2 ? 0 : variant==3 ? 0x803b0004u : 0x807b0800u;
        assert(readReply(c,Sm8750ContractStatus,flags,variant==4 ? 6000 : 4200,variant==11 ? 2 : 0)==1);
        if(variant==5) c.quarantined=1;
        if(variant==6) c.notify_pending=1;
        pump(variant==4 || variant==7 ? 6100 : 4300);
        expect(attempts==1 && session.port.in_flight==1,"old or changing UCSI state released recovery");
    }
    for(unsigned used : {12u,13u,15u,16u}) {
        startMissingReply();
        pump(2600); pump(4100);
        confirmCurrent(4200);
        queueUsed=used;
        pump(4300);
        assert(attempts==2 && command==0x10);
        assert(session.port.in_flight==(used<=12 ? 2 : 1));
        for(unsigned i=1;i<30;++i) pump(4300+i*1000);
        assert(attempts==2);
    }
    startMissingReply();
    pan[20]=4;
    incoming(pan,32,1200);
    pump(2600); pump(4100);
    confirmCurrent(4200);
    const auto saved=session.port;
    refuse=true; pump(4300);
    assert(command==0x11 && attempts==2 && session.port.in_flight==1);
    assert(session.port.pending==saved.pending && session.port.head==saved.head);
    pump(4301); pump(7299);
    expect(!session.wire.probe && wakes==1,"refusal immediately reissued a UCSI probe");
    pump(7300);
    assert(session.wire.probe && attempts==2);
    refuse=false;
    incoming(reply,12,7350);
    pump(7400);
    assert(command==0x11 && attempts==3 && !session.port.pending);
    pan[20]=0x44;
}
static void lostAck() {
    uint8_t reply[12]{12,128,0,0,1,0,0,0,0x15};
    for(unsigned version : {0x110u,0x200u,0x210u}) {
        startMissingReply(version);
        incoming(reply,12,1101);
        // The first genuine port-0 ACK goes unanswered. A second port
        // reports, and its own ACK must not be replaced with the first.
        pan[20]=4;
        incoming(pan,32,1200);
        pump(1200);
        assert(attempts==2 && command==0x11 && connector==0);
        pan[12]=2;
        incoming(pan,32,1300);
        pan[12]=0; pan[20]=0x44;
        pump(2700); pump(4200);
        assert(session.port.pending==1 && attempts==2 && wakes==1);
        confirmCurrent(4300);
        pump(4310);
        assert(attempts==3 && command==0x11 && connector==2 && session.port.in_flight==2);
        incoming(reply,12,4400);
        incoming(reply,12,4400);
        assert(!session.port.in_flight && !session.port.pending);
        incoming(pan,32,4500);
        pump(4501);
        assert(attempts==4 && command==0x11 && connector==0);
        incoming(reply,12,4502);
        pump(15000);
        assert(!session.port.in_flight && !session.port.pending && attempts==4);
    }
    // A wake between a verified STATUS and the send invalidates proof.
    startMissingReply();
    pump(2600); pump(4100);
    confirmCurrent(4200);
    assert(session.wire.confirmed);
    clockMs=4300;
    wake();
    pump(4300);
    assert(attempts==1 && !session.wire.confirmed && session.port.in_flight==1);
    // A non-quarantining error also observes the recovery backoff.
    pump(7300);
    auto &c=session.contract;
    assert(session.wire.probe==7300);
    c.in_flight=SM8750_CONTRACT_READ;
    c.stage=Sm8750ContractStatus;
    Frame f{};
    f.size=64;
    const uint8_t failed[]={11,128,0,0,1,0,0,0,0x11,0,0,0,0x10,1};
    memcpy(f.bytes,failed,sizeof failed);
    f.bytes[60]=1;
    const uint64_t now=7400;
#include "route.inc"
    assert(change<0 && !c.quarantined && !session.wire.probe);
    pump(7401); pump(10399);
    assert(!session.wire.probe && attempts==1 && wakes==1);
}
static void channelBoundary() {
    startMissingReply();
    uint8_t ordinary[12]{10,128};
    for(unsigned i=0;i<32;++i) receive(nullptr,ordinary,12);
    receive(nullptr,pan,32);
    const auto count=runtime.count;
    channelLink(nullptr,1);
    assert(runtime.count==count);
    channelLink(nullptr,0); channelLink(nullptr,1);
    receive(nullptr,pan,32);
    expect(runtime.count==1 && runtime.inbox[runtime.head].epoch==runtime.epoch,
           "old channel pressure discarded the new generation's only HPD-high");
    pump(6000);
    assert(!wakes && attempts==1);
    session.epoch=runtime.epoch;
    ++pdGeneration;
    receive(nullptr,pan,32);
    assert(runtime.count==1 && runtime.inbox[runtime.head].pd==pdGeneration);
    pump(7000);
    assert(!wakes && attempts==1);
}
int main() {
    ordering();
    inbox();
    subscription();
    missingHigh();
    recoveryBudget();
    timedRecovery();
    blockedChannel();
    recoveryControls();
    lostAck();
    channelBoundary();
    if(errors) return 1;
    puts("PASS UCSI 1.1/2.0/2.1 probe and verify, 65 full inbox cycles, 806400 PAN arrival cases, missing HPD and relink");
    puts("PASS missing PAN replies, single wake, independent UCSI progress, bounded recovery, late replies and channel changes");
}
