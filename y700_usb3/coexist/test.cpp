// SPDX-License-Identifier: GPL-2.0-only
#include "../test_usb_hardware.h"
#include "Dock.h"
#include "Sink.h"
#include <array>

using y700dpa::Phase;
using y700dpa::Packet;
using y700dock::Data;
extern unsigned auxMode[2];
extern "C" void y700_port_status(unsigned,unsigned);
constexpr unsigned dockFlags=(2u<<29)|(1u<<19)|(3u<<16)|(3u<<21);
constexpr unsigned headsetFlags=(6u<<29)|(1u<<19)|(1u<<20)|(1u<<16);

Sm8750PortEvent report(unsigned seq,unsigned pin,unsigned cc,bool hpd=true) {
    Sm8750PortEvent e{seq,32,{12,128,0,0,2,0,0,0,0x16,0,1,0xff,0,0,2,0,0,0,1,0xff,0}};
    e.data[13]=cc-1;
    e.data[14]=(pin==4 || pin==6)?3:2;
    e.data[20]=pin|(hpd?64:0);
    return e;
}

struct Machine : Hardware {
    Screen &screen;
    uint64_t id=1, dataId=1;
    unsigned selected=1, sharedWrites=0, pcm=0, ready=0, stopped=0;
    bool currentCable=true, displayClock=true, displayMapped=true, reboot=false;
    bool framebuffer=true;
    uint64_t granted=0;
    bool dataMapped=true,domainReady=true;
    Machine(Model &m,Screen &v):Hardware(m),screen(v) {
        held=true; v.com=q; v.ref=&clock[ref]; v.aux=&clock[aux];
        v.comAux=&clock[com]; v.pipe=&clock[pipe];
    }
    bool comboHeld(uint64_t x) {return pinned() && id==x;}
    bool comboCurrent(uint64_t x) {return comboHeld(x) && currentCable && writes<revokeAt;}
    bool dataCurrent(uint64_t x,uint64_t d) {return comboCurrent(x) && selected==1 && d==dataId;}
    bool dataHeld(uint64_t x,uint64_t d) {return comboHeld(x) && dataMapped && d && d==granted;}
    bool displayAccessible(uint64_t x) {return comboHeld(x) && displayMapped;}
    bool framebufferReady(uint64_t x) {return displayAccessible(x) && framebuffer;}
    bool linkClocked(uint64_t x) {return displayAccessible(x) && displayClock && screen.linkUp();}
    bool dspCurrent(uint64_t x) {return x==7 && !reboot;}
    bool dspGone(uint64_t) {return reboot;}
    bool clean(const void *,unsigned n) {return n==1920;}
    static bool video(uint64_t a) {return a>=sm8750dp::kDpLink && a<sm8750dp::kDpLink+sm8750dp::kDpLinkBytes;}
    uint32_t rd(uint64_t a) {
        if (a==kGcc+kGccUsb3PhyGdsc+kGdscCfgOff) return domainReady?kGdscPowerUpComplete:0;
        if (!video(a)) return Hardware::rd(a);
        assert(linkClocked(id));
        return screen.link[(a-sm8750dp::kDpLink)/4];
    }
    void wr(uint64_t a,uint32_t value) {
        if (video(a)) {
            assert(linkClocked(id));
            auto off=a-sm8750dp::kDpLink;
            assert(off==sm8750dp::kLinkLevels || (off>=0x200 && off<=0x2ac));
            screen.link[off/4]=value;
            return;
        }
        if (a==ref || a==aux || a==com || (a>=kQmp && a<kQmp+0x1000)) {
            assert(!screen.linkUp() && !started());
            ++sharedWrites;
            if (a>=kQmp && a<kQmp+0x1000 && writes+1==dropAt) {++writes; return;}
        }
        // USB host writes must be confined to the original test HAL.
        Hardware::wr(a,value);
    }
    Sm8750OutputSink sink() {
        return {this,[](void *p,uint64_t){++static_cast<Machine *>(p)->ready;},
            [](void *p,int){++static_cast<Machine *>(p)->stopped;},
            [](void *p,int16_t *,uint32_t,uint64_t)->uint32_t {++static_cast<Machine *>(p)->pcm;return 0;}};
    }
};
constexpr y700dock::Power power{true,true,true,true,true};
struct Rig {
    Model m;
    Screen display;
    Machine b;
    y700dock::Dock<Machine,Screen> dock;
    unsigned cc,pin;
    Sm8750UsbcObservation status{};
    uint32_t presence=2;
    std::array<int16_t,y700dpa::playbackBytes/2> pcm{};
    Packet tx{};
    uint64_t ms=30;
    decltype(b.clock) initial;
    explicit Rig(unsigned assignment=4,unsigned orientation=1)
      :display(assignment==4 || assignment==6 ? 2:4),b(m,display),dock(b,display),
       cc(orientation),pin(assignment),initial(b.clock) {
        status.version=status.owned=status.ready=status.valid=status.connector=1;
        status.generation=status.seq=1; status.status_bytes=9; status.ucsi_version=0x120;
        status.updated_ms=1; status.expires_ms=50000;
        status.status[2]=0x3b; status.status[3]=0x40;
        if (pin==3 || pin==5) initial[Hardware::ref]=b.clock[Hardware::ref]=1;
        y700_port_status(1,dockFlags);
    }
    void open(bool hpd=true) {assert(dock.open(b.id,report(1,pin,cc,hpd),cc,power));}
    Data data() {return {b.selected,cc,b.dataId,true,true};}
    Progress start() {
        ControllerLoan loan;
        assert(loan.begin(ms,0,false));
        assert(dock.dataFree());
        b.granted=b.dataId;
        return dock.startUsb(loan,data(),status,ms,&presence);
    }
    Progress poll() {return dock.pollUsb(data(),status,ms,&presence);}
    void connect(unsigned speed=5) {
        assert(start()==Progress::training);
        b.run();
        b.port=kPortCcs|kPortPed|kPortPp|(speed<<10);
        ms+=1;
        assert(poll()==Progress::training);
        ms+=20;
        assert(poll()==(speed==5?Progress::gen2:Progress::gen1));
    }
    bool audio() {
        y700dpa::Resources r{};
        r.dspGeneration=7; r.playback=pcm.data();
        r.playbackExclusive=r.pcmMapped=r.awake=true;
        return dock.startAudio(r,b.sink(),70,false);
    }
    unsigned next() {++ms; return dock.nextAudio(tx,ms,ms*100);}
    void ack(unsigned error=0) {
        GprPacket cmd{},ans{};
        assert(gpr_decode(tx.data,sizeof(tx.data),&cmd)==GprOk);
        ans.dst_domain=GPR_DOMAIN_APPS; ans.src_domain=GPR_DOMAIN_ADSP;
        ans.src_port=cmd.dst_port; ans.dst_port=cmd.src_port; ans.token=cmd.token;
        ans.opcode=GPR_OP_BASIC_RESULT;
        uint32_t data[]={cmd.opcode,error,0,0};
        unsigned bytes=8;
        if (cmd.opcode==AR_OP_MEM_MAP && !error) {
            data[0]=123; bytes=4; ans.opcode=AR_OP_MEM_MAP_DONE;
        } else if (cmd.opcode==AR_OP_WRITE) {
            memcpy(data,cmd.payload,12);
            data[3]=error; bytes=16; ans.opcode=AR_OP_WRITE_DONE;
        }
        Packet rx{};
        unsigned n=gpr_encode(rx.data,sizeof(rx.data),&ans,data,bytes);
        assert(dock.receiveAudio(rx.data,n,ms*100));
    }
    void sound() {
        assert(audio());
        for(unsigned i=0;i<17;i++) { assert(next()); ack(); }
        assert(dock.audioPhase()==Phase::playing && b.ready && b.pcm);
        assert(display.link[0x200/4]&1);
    }
    void drain() {
        for(unsigned i=0;i<18 && dock.audioPhase()!=Phase::idle;i++) if(next()) ack();
        assert(dock.audioPhase()==Phase::idle && !(display.link[0x200/4]&1));
    }
    void usbOff() {
        assert(!dock.returnUsb(false) && !dock.returnUsb(true));
        b.halt();
        assert(dock.returnUsb(true) && dock.dataFree());
        assert(m.qsGeneral==13 && !b.started());
    }
    void restored() {
        assert(!dock.active() && !display.linkUp() && m.violations.empty() && b.clock==initial);
        assert(b.q[0]==1 && b.q[1]==1 && b.q[2]==0 && b.q[4]==0x80 && !b.q[7]);
        assert(m.qsGeneral==13 && prtcap(m.gctl)==kPrtcapDevice);
    }
    void close() {
        dock.withdraw();
        drain();
        if (!dock.dataFree()) usbOff();
        assert(dock.close());
        restored();
    }
};

void together() {
    for (unsigned pin:{4u,6u}) for (unsigned cc:{1u,2u}) for (bool videoFirst:{false,true}) {
        Rig f(pin,cc);
        f.open();
        auto writes=f.b.sharedWrites;
        assert(f.dock.mixed() && f.b.q[0]==3 && !f.b.q[1] && !f.b.q[7] && (f.b.q[4]&3)==cc+1);
        if (!videoFirst) f.connect();
        assert(f.dock.display() && f.display.trainedLink().lanes==2);
        f.sound();
        if (videoFirst) f.connect();
        assert(f.poll()==Progress::gen2 && f.dock.displaying());
        // A short-edge notification never consumes a long-edge sequence.
        auto other=report(2,3,cc);
        other.data[12]=1;
        assert(!f.dock.notice(1,other));
        assert(f.dock.audioPhase()==Phase::playing && f.poll()==Progress::gen2);
        const auto audioBefore=f.b.pcm;
        for(unsigned i=0;i<8;i++) {
            f.b.selected=2; ++f.b.dataId;
            assert(f.poll()==Progress::drain);
            f.usbOff();
            assert(f.dock.displaying() && f.dock.audioPhase()==Phase::playing);
            assert(f.next()); f.ack();
            assert(f.start()==Progress::idle && f.b.sharedWrites==writes);
            f.b.selected=1; ++f.b.dataId;
            assert(f.start()==Progress::idle);
            ++f.status.seq; ++f.status.generation;
            f.connect(i%2?5:4);
            assert(f.next()); f.ack();
            assert(f.b.sharedWrites==writes && f.display.starts==1 && !f.display.stops);
        }
        assert(f.b.pcm==audioBefore+16 && !f.b.stopped);
        assert(f.dock.notice(1,report(2,pin,cc,false)));
        assert(!f.dock.display() && f.display.linkUp());
        f.drain();
        assert(!f.dock.display() && !f.display.linkUp() && f.poll()==Progress::gen2);
        assert(f.dock.notice(1,report(3,pin,cc,true)));
        assert(f.dock.display()); f.sound();
        assert(f.b.sharedWrites==writes && f.poll()==Progress::gen2);
        f.close();
    }
    puts("D/F both orientations and start orders, DP + PCM + Gen2, 64 USB handoffs with uninterrupted video/audio passed");
}
void fourLanes() {
    for (unsigned pin:{3u,5u}) for (unsigned cc:{1u,2u}) {
        Rig f(pin,cc);
        f.open();
        assert(!f.dock.mixed() && f.start()==Progress::idle && f.dock.dataFree());
        f.b.selected=2;
        assert(f.dock.display() && f.display.trainedLink().lanes==4);
        f.sound();
        assert(!f.b.writes && f.start()==Progress::idle);
        assert(f.dock.displaying() && f.dock.audioPhase()==Phase::playing);
        f.close();
    }
    puts("C/E retained 4-lane DP and PCM without an SS claim");
}

void hotplug() {
    Rig f;
    f.open(false); f.connect();
    const auto writes=f.b.writes;
    assert(!f.dock.display() && !f.audio() && f.poll()==Progress::gen2);
    assert(f.dock.notice(1,report(2,4,1)));
    f.display.fail=true;
    assert(!f.dock.display() && !f.audio() && f.poll()==Progress::gen2);
    f.display.fail=false;
    f.display.audio=false;
    assert(f.dock.display() && !f.audio() && f.dock.displaying());
    f.display.audio=true;
    assert(f.dock.display({},true)); f.sound();
    auto gen=f.dock.videoGeneration();
    auto irq=report(3,4,1);
    irq.data[20]|=128;
    assert(f.dock.notice(1,irq) && f.dock.display());
    assert(f.dock.videoGeneration()==gen && f.dock.audioPhase()==Phase::playing);
    assert(!f.dock.notice(1,irq));
    ++irq.sequence; f.display.badIrq=true;
    assert(f.dock.notice(1,irq) && !f.dock.display() && f.display.linkUp());
    f.drain();
    assert(f.dock.display() && f.dock.videoGeneration()>gen && f.poll()==Progress::gen2);
    f.sound();
    // Headset activity on connector 2 cannot steal AUX from connector 1.
    y700_port_status(2,headsetFlags);
    assert(auxMode[0]==2 && auxMode[1]==1 && f.dock.display());
    assert(f.next()); f.ack();
    y700_port_status(2,0);
    assert(auxMode[0]==2 && !auxMode[1] && f.b.writes==writes);
    // Loss of the original AUX grant while the long cable is still reserved.
    y700_port_status(1,0);
    assert(!f.dock.display() && f.display.linkUp());
    f.drain();
    assert(!f.dock.display() && !f.display.linkUp() && !auxMode[0]);
    f.b.currentCable=false;
    assert(f.poll()==Progress::drain);
    f.close();
    puts("HPD low/high, stream failure, EDID, healthy/lost EQ IRQ and original port arbitration passed");
}

void transition() {
    Rig f(4,1);
    f.open(); f.connect();
    assert(f.dock.display()); f.sound();
    const auto changed=report(2,6,2);
    assert(!f.dock.notice(2,changed));
    assert(f.dock.notice(1,changed) && f.dock.draining());
    assert(!f.dock.close() && f.display.linkUp() && !f.dock.displaying());
    assert(f.poll()==Progress::drain && !f.dock.open(2,changed,2,power));
    f.usbOff();
    assert(!f.dock.close() && f.b.q[0]==3);
    f.drain();
    f.b.displayMapped=false;
    assert(!f.dock.close() && f.display.linkUp());
    f.b.displayMapped=true;
    assert(f.dock.close()); f.restored();
    f.b.id=2; f.cc=2; f.pin=6;
    assert(!f.dock.open(2,report(1,6,2),2,power));
    assert(!f.dock.open(2,report(2,4,1),1,power));
    assert(f.dock.open(2,changed,2,power));
    f.connect();
    assert(f.dock.display()); f.sound();
    assert(!f.dock.notice(1,report(3,4,1)));
    assert(f.dock.notice(2,report(3,3,1)));
    f.close();
    f.b.id=3;
    assert(f.dock.open(3,report(3,3,1),1,power) && !f.dock.mixed());
    assert(f.start()==Progress::idle && f.dock.dataFree());
    f.close();
    f.b.id=4;
    assert(!f.dock.open(4,report(3,3,1),1,power));
    puts("D to F to C renegotiation, delayed cleanup, one-time replay and stale rejection passed");
}

void failedCom() {
    unsigned n=0;
    {
        Rig f; f.open(); n=f.b.writes;
        assert(n==9); f.close(); assert(f.b.writes==2*n);
    }
    for(unsigned i=1;i<=n;++i) {
        for(bool revoke:{false,true}) {
            Rig f;
            if(revoke) f.b.revokeAt=i;
            else f.b.dropAt=i;
            assert(!f.dock.open(1,report(1,4,1),1,power));
            f.restored();
        }
        Rig f;
        f.open(); f.b.dropAt=n+i;
        assert(!f.dock.close() && f.dock.active());
        assert(f.dock.close()); f.restored();
    }
    {
        Rig f; f.open(); f.b.revoked=true;
        assert(!f.dock.close() && f.b.writes==n);
        f.b.revoked=false; f.close();
    }
    puts("All 9 combo stores cancelled, dropped and interrupted on restore (27 injections) passed");
}

void usbAloneFails() {
    Rig f; f.open();
    assert(f.dock.display()); f.sound();
    const auto n=f.b.sharedWrites;
    auto check=[&] {
        assert(f.dock.displaying() && f.dock.audioPhase()==Phase::playing);
        assert(f.b.sharedWrites==n && f.display.starts==1 && !f.display.stops);
        assert(f.next()); f.ack();
    };
    f.b.lock=false;
    assert(f.start()==Progress::idle && f.dock.dataFree() && !f.b.started());
    check();
    f.b.lock=true; ++f.b.dataId; ++f.status.seq;
    f.connect();
    f.b.port=0x0e2802a0;
    assert(f.poll()==Progress::training);
    f.ms+=3000;
    assert(f.poll()==Progress::training);
    f.b.port=kPortCcs|kPortPed|kPortPp|(5u<<10);
    assert(f.poll()==Progress::training);
    f.ms+=20;
    assert(f.poll()==Progress::gen2);
    check();
    f.m.usbsts|=kUsbStsHse;
    assert(f.poll()==Progress::drain);
    f.usbOff(); check();
    ++f.b.dataId; ++f.status.seq;
    f.connect();
    ++f.status.seq; f.presence+=4;
    assert(f.poll()==Progress::drain);
    f.usbOff();
    ++f.b.dataId; ++f.status.seq;
    assert(f.start()==Progress::idle);
    assert(f.dock.notice(1,report(2,4,1)));
    f.connect();
    ++f.status.generation; ++f.status.seq;
    assert(f.poll()==Progress::drain);
    f.usbOff(); check();
    ++f.b.dataId; ++f.status.seq;
    f.connect();
    f.b.port=kPortCcs|kPortPp;
    assert(f.poll()==Progress::training);
    f.ms+=2000;
    assert(f.poll()==Progress::drain);
    f.usbOff(); check(); f.close();
    puts("USB failure isolation, downstream hotplug, new UCSI generation and training deadline passed");
}

void audioAloneFails() {
    Rig f; f.open(); f.connect();
    assert(f.dock.display()); f.sound();
    f.dock.stopAudio();
    assert(f.next()); f.ack(1);
    assert(!f.next() && f.dock.audioPhase()==Phase::blocked);
    assert(f.dock.needsDspRecovery() && !f.dock.recovered());
    assert(f.poll()==Progress::gen2 && f.dock.displaying() && !f.audio());
    assert(!f.dock.display({},true) && f.display.linkUp());
    f.b.selected=2; ++f.b.dataId;
    assert(f.poll()==Progress::drain);
    f.usbOff();
    assert(!f.dock.close() && f.display.linkUp() && f.b.q[0]==3);
    f.b.reboot=true;
    assert(f.dock.recovered() && f.dock.audioPhase()==Phase::idle);
    f.close();
    puts("DSP stop rejection held the link without blocking USB handoff; confirmed recovery passed");
}

void guards() {
    for(unsigned i=0;i<13;i++) {
        Rig f;
        auto e=report(1,4,1);
        auto p=power;
        switch(i) {
        case 0: e.data[10]=0; break;
        case 1: e.length=16; break;
        case 2: e.data[12]=1; break;
        case 3: e.data[13]=1; break;
        case 4: e.data[14]=2; break;
        case 5: e.data[18]=2; break;
        case 6: e.data[20]=2; break;
        case 7: p.reserved=false; break;
        case 8: p.l3g=false; break;
        case 9: p.idle=false; break;
        case 10: f.b.domain=0; break;
        case 11: f.b.currentCable=false; break;
        case 12: f.b.domainReady=false; break;
        }
        assert(!f.dock.open(1,e,1,p) && !f.b.writes && !f.dock.active());
    }
    for(unsigned i=0;i<6;i++) {
        Rig f;
        if(i==0) f.b.q[0]=3;
        if(i==1) f.b.q[7]=5;
        if(i==2) f.b.q[(kPcs+kPcsSwReset)/4]=0;
        if(i==3) f.b.clock[Hardware::pipe]=1;
        if(i==4) f.b.stuckAux=true;
        if(i==5) f.b.q[4]=kTypecInvertCc;
        const auto clocks=f.b.clock;
        assert(!f.dock.open(1,report(1,4,1),1,power) && !f.b.touches && f.b.clock==clocks);
    }
    Rig f;
    assert(f.dock.open(1,report(~0u,4,1),1,power));
    assert(f.dock.notice(1,report(0,4,1)));
    assert(!f.dock.notice(1,report(~0u,4,1)));
    auto n=f.b.writes;
    ControllerLoan loan;
    assert(f.dock.startUsb(loan,f.data(),f.status,f.ms)==Progress::idle);
    assert(loan.begin(f.ms,0,false));
    for(unsigned i=0;i<6;i++) {
        auto d=f.data();
        auto o=f.status;
        if(i==0) d.released=false;
        if(i==1) d.locked=false;
        if(i==2) d.cc=2;
        if(i==3) d.selected=2;
        if(i==4) ++d.route;
        if(i==5) o.connector=2;
        assert(f.dock.startUsb(loan,d,o,f.ms,&f.presence)==Progress::idle && f.b.writes==n);
    }
    f.close();
    puts("Wire reports, power, busy COM/PCS/PIPE, wraparound, controller and route guards passed");
}

void modeset() {
    Rig f;
    f.open(); f.connect();
    const auto n=f.b.writes;
    f.b.framebuffer=false;
    assert(!f.dock.display() && !f.dock.catalog() && !f.audio() && !auxMode[0]);
    f.b.framebuffer=true;
    assert(f.dock.display());
    auto menu=*f.dock.catalog();
    assert(menu.count==2 && menu.find(menu.activeId)->width==1920);
    auto qhd=menu.items[menu.items[0].width==2560?0:1];
    assert(qhd.width==2560 && qhd.height==1440 && qhd.refreshHz==120);
    f.sound();
    auto invalid=qhd; invalid.pixelHz++;
    assert(!f.dock.display(invalid) && f.dock.audioPhase()==Phase::playing);
    assert(!f.dock.display(qhd) && !f.dock.catalog() && f.display.linkUp());
    f.drain();
    assert(f.dock.display(qhd) && f.poll()==Progress::gen2);
    assert(f.dock.catalog()->activeId==qhd.id && f.dock.catalog()->generation!=menu.generation);
    f.sound();
    f.display.rejectQhd=true;
    assert(!f.dock.display(qhd,true));
    f.drain();
    assert(f.dock.display(qhd,true) && f.dock.catalog()->activeId==menu.activeId);
    f.sound();
    assert(f.b.writes==n && f.poll()==Progress::gen2 && f.b.ready==3);
    f.close();
    puts("Generated DP bridge, 2-lane HBR3 1080p60 to 1440p120, DPU rejection and fallback with SS running passed");
}

void pinnedReturn() {
    Rig f;
    f.open(); f.connect();
    assert(f.dock.display()); f.sound();
    f.b.dataMapped=false;
    const auto n=f.b.writes,reads=f.b.portsRead;
    assert(f.poll()==Progress::drain);
    f.b.halt();
    assert(!f.dock.returnUsb(true) && !f.dock.dataFree());
    assert(f.b.writes==n && f.b.portsRead==reads && f.dock.displaying());
    assert(f.next()); f.ack();
    f.b.dataMapped=true;
    assert(f.dock.returnUsb(true) && f.dock.dataFree());
    assert(f.dock.displaying() && f.dock.audioPhase()==Phase::playing);
    f.b.framebuffer=false;
    assert(!f.dock.display() && f.display.linkUp());
    f.drain();
    assert(!f.dock.display() && !f.display.linkUp());
    f.close();
    puts("No USB writes after mapping loss; return retry and framebuffer withdrawal passed");
}

int main() {
    checkBudget(); together();
    pinnedReturn();
    modeset();
    guards(); usbAloneFails(); audioAloneFails();
    fourLanes(); hotplug(); transition(); failedCom();
    assert(!failures);
}
