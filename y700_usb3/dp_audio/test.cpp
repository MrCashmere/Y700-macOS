// SPDX-License-Identifier: GPL-2.0-only
#include "Output.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>

using namespace y700dpa;
using namespace sm8750dp;

using Edid=std::array<uint8_t,256>;
void checksum(uint8_t *b) {
    b[127]=0;
    for (unsigned i=0;i<127;i++) b[127]-=b[i];
}
Edid monitor() {
    Edid e={0,255,255,255,255,255,255,0};
    e[18]=1; e[19]=4; e[20]=0x80; e[126]=1;
    auto b=e.data()+128;
    b[0]=2; b[1]=3; b[2]=8; b[4]=0x23; b[5]=9; b[6]=4; b[7]=1;
    checksum(e.data()); checksum(b);
    return e;
}
void testEdid() {
    auto e=monitor();
    auto b=e.data()+128;
    auto ok=[&]{checksum(b);return acceptsStereo(e.data(),e.size());};
    assert(ok());
    for (unsigned i=0;i<e.size();i++) {
        assert(!acceptsStereo(e.data(),i));
        e[i]^=1; assert(!acceptsStereo(e.data(),e.size())); e[i]^=1;
    }
    b[5]=0x11; assert(!ok()); // AC-3 alone
    b[5]=8; assert(!ok());    // mono
    b[5]=9; b[6]=2; assert(!ok());
    b[2]=11; b[4]=0x26; b[8]=9; b[9]=4; b[10]=4;
    assert(!ok()); // no single LPCM descriptor grants both
    b[3]=0x40; assert(ok());
    b[4]=0x25; assert(!ok());
    b[4]=0x3f; assert(!ok());
    b[2]=0; assert(ok());
    b[2]=3; assert(!ok());
    b[2]=128; assert(!ok());
    e=monitor(); e[18]=0; checksum(e.data()); assert(!ok());
    std::array<uint8_t,384> extended{};
    e=monitor();
    memcpy(extended.data(),e.data(),256);
    extended[126]=2; checksum(extended.data());
    extended[256]=0x70;
    assert(!acceptsStereo(extended.data(),extended.size()));
    checksum(extended.data()+256);
    assert(acceptsStereo(extended.data(),extended.size()));
    puts("CTA stereo, basic audio, incompatible sinks, extension checksums and bounds passed");
}

struct Board {
    std::array<uint32_t,kDpLinkBytes/4> regs{};
    bool granted=true, held=false, connected=true, clock=true, reset=false;
    bool cleanOK=true, releaseOK=true;
    uint64_t generation=17;
    unsigned writes=0,reads=0,cancel=0,drop=0,stops=0,ready=0,pulls=0,cleaned=0;
    bool failed=false;
    Board() {
        regs[0]=1;
        regs[kLinkConfigCtrl/4]=0x230;
        regs[kLinkMainlinkReady/4]=1;
        regs[kLinkLevels/4]=0x0a08;
        regs[0x200/4]=0x100;
        regs[0x210/4]=0x40000000;
        regs[0x228/4]=0x20000;
        regs[0x22c/4]=0x8003;
        regs[0x294/4]=0xf9240000;
    }
    bool tryPin(const Link &l,const Buffer &) {
        assert(!held);
        return held=granted && l.generation==generation;
    }
    bool accessible(const Link &l) const { return held && clock && l.generation==generation; }
    bool current(const Link &l) const {return accessible(l) && connected;}
    bool unpin(const Link &) {
        assert(held);
        if (!releaseOK) return false;
        held=false; return true;
    }
    bool dspGone(const Link &) const { return reset; }
    bool clean(const void *,unsigned n) { assert(held && n==1920); ++cleaned; return cleanOK; }
    unsigned index(uint64_t addr) const {
        assert(held && clock && addr>=kDpLink && addr<kDpLink+kDpLinkBytes && addr%4==0);
        return unsigned((addr-kDpLink)/4);
    }
    uint32_t rd(uint64_t addr) { ++reads; return regs[index(addr)]; }
    void wr(uint64_t addr,uint32_t bits) {
        unsigned i=index(addr);
        const auto delta=bits^regs[i];
        switch (i*4) {
        case kLinkLevels: assert(!(delta&~31u)); break;
        case 0x200: assert(!(delta&~1u)); break;
        case 0x210: assert(!(delta&~0x80004130u)); break;
        case 0x228: assert(!(delta&~0x100066u)); break;
        case 0x22c: assert(!(delta&~3u)); break;
        case 0x230: case 0x234: case 0x240: case 0x244: case 0x278: case 0x27c:
        case 0x290: case 0x294: case 0x2a8: case 0x2ac: break;
        default: assert(false);
        }
        ++writes;
        if (writes!=drop) regs[i]=bits;
        if (writes==cancel) connected=false;
    }
    Sm8750OutputSink source() {
        return {this,
            [](void *p,uint64_t now){assert(now);++static_cast<Board *>(p)->ready;},
            [](void *p,int error){auto &b=*static_cast<Board *>(p); ++b.stops; b.failed=error;},
            [](void *p,int16_t *dst,uint32_t n,uint64_t)->uint32_t {
                auto &b=*static_cast<Board *>(p);
                assert(b.ready && n==frames); ++b.pulls;
                dst[0]=1234; dst[1]=-2345; return 1;
            }};
    }
};
uint32_t word(const Packet &p,unsigned i) {
    uint32_t v; memcpy(&v,p.data+4*i,4); return v;
}
struct Fixture {
    Board b;
    decltype(b.regs) original=b.regs;
    Link l{{540000,4},17,1,true,true,true};
    Endpoint<Board> ep{b};
    Edid e=monitor();
    std::array<int16_t,playbackBytes/2> memory{};
    Buffer region{memory.data(),pcmIova,mapBytes};
    uint64_t now=10;
    Packet tx{};
    bool start() {return ep.start(l,e.data(),e.size(),region,b.source(),100,false);}
    unsigned next() {
        ++now;
        unsigned n=ep.next(tx,now,now*100);
        if (n) assert(n<=512 && (word(tx,0)>>8)==n);
        return n;
    }
    template<class E> bool acknowledge(E &target,const Packet &cmd,unsigned status=0,unsigned delta=0,bool foreign=false) {
        const auto op=word(cmd,5);
        GprPacket p{};
        p.dst_domain=GPR_DOMAIN_APPS; p.src_domain=foreign ? GPR_DOMAIN_MODEM : GPR_DOMAIN_ADSP;
        p.dst_port=word(cmd,2); p.src_port=word(cmd,3); p.token=word(cmd,4)+delta;
        p.opcode=GPR_OP_BASIC_RESULT;
        uint32_t data[]={op,status,0,0};
        unsigned bytes=8;
        if (op==AR_OP_MEM_MAP && !status) {p.opcode=AR_OP_MEM_MAP_DONE; data[0]=0x7788; bytes=4;}
        if (op==AR_OP_WRITE) {
            p.opcode=AR_OP_WRITE_DONE;
            data[0]=word(cmd,6); data[1]=word(cmd,7); data[2]=word(cmd,8); data[3]=status;
            bytes=16;
        }
        Packet ack{};
        auto n=gpr_encode(ack.data,sizeof(ack.data),&p,data,bytes);
        return target.receive(ack.data,n,now*100);
    }
    bool reply(const Packet &cmd,unsigned status=0,unsigned delta=0,bool foreign=false) {
        return acknowledge(ep,cmd,status,delta,foreign);
    }
    void open(unsigned count=12) {
        assert(start());
        for (unsigned i=0;i<count;i++) {
            unsigned n=next();
            assert(n && ep.state()==Phase::opening);
            if (!i) {
                assert(n==512 && word(tx,9)==472 && word(tx,15)==deviceGraph);
                assert(word(tx,5)==AR_OP_GRAPH_OPEN);
                assert(!reply(tx,0,1) && !reply(tx,0,0,true));
            }
            if (i==2) {
                assert(n==128 && word(tx,10)==dpSink && word(tx,14)==48000 && word(tx,15)==0x20010);
                assert(word(tx,19)==0x08001018 && word(tx,22)==1 && word(tx,25)==0x08001154);
                assert(!word(tx,28) && !word(tx,29) && !word(tx,30));
            }
            if (i==3) assert(word(tx,n/4-3)==dpInput && word(tx,n/4-2)==2);
            if (i==7) assert(word(tx,5)==AR_OP_MEM_MAP && word(tx,10)==mapBytes);
            if (i<10) assert(!b.writes);
            assert(reply(tx));
        }
    }
    void finish(bool error=false) {
        ep.stop();
        for (unsigned i=0;i<18 && ep.state()!=Phase::idle;i++) {
            if (next()) {
                auto op=word(tx,5);
                assert(op==AR_OP_GRAPH_STOP || op==AR_OP_MEM_UNMAP || op==AR_OP_GRAPH_CLOSE);
                assert(reply(tx));
            }
        }
        assert(ep.state()==Phase::idle && b.stops==1 && b.failed==error && !b.held);
        assert(b.regs==original);
    }
};
void testTransport() {
    Fixture f;
    f.open();
    assert(f.b.regs[0x240/4]==0xce020000 && f.b.regs[0x244/4]==0x67010000);
    assert(f.b.regs[0x234/4]==0x33443517 && f.b.regs[0x2ac/4]==0x3344d71b);
    assert(f.b.regs[0x2a8/4]==0x84840000 && f.b.regs[0x294/4]==0xf9244b0f);
    assert(f.b.regs[0x210/4]==0xc0004120 && f.b.regs[0x228/4]==0x120066);
    std::array<Packet,depth> queue{};
    f.memory.fill(100);
    for (auto &p:queue) {
        assert(f.next() && word(f.tx,5)==AR_OP_WRITE && word(f.tx,9)==1920);
        p=f.tx;
    }
    assert(!f.next() && !f.b.ready && !f.b.pulls && f.ep.state()==Phase::priming);
    assert(!f.reply(queue[0],0,slots) && !f.reply(queue[0],0,0,true));
    for (auto &p:queue) assert(f.reply(p));
    assert(f.ep.state()==Phase::playing && f.b.ready==1);
    for (unsigned i=0;i<40;i++) {
        if (i==20) f.ep.volume(100,true);
        assert(f.next() && f.b.pulls==i+1);
        auto ptr=f.memory.data()+((depth+i)%slots)*frames*2;
        assert(ptr[0]==(i<20?1234:0) && ptr[1]==(i<20?-2345:0));
        for(unsigned j=2;j<frames*2;++j) assert(!ptr[j]);
        assert(f.reply(f.tx));
    }
    assert(f.b.cleaned==44);
    f.finish();
    puts("Stock graph, stereo PCM, GPR replies, priming, underrun silence, mute and DMA wrap passed");
}
void testDisplay() {
    for (auto lanes:{1u,2u,4u}) for(unsigned rate=0;rate<4;rate++) {
        Fixture f;
        constexpr uint32_t rates[]={162000,270000,540000,810000};
        f.l.trained={rates[rate],lanes};
        f.b.regs[kLinkConfigCtrl/4]=(lanes-1)<<4;
        f.original=f.b.regs;
        f.open();
        assert((f.b.regs[0x210/4]&0x30)==rate*16);
        assert((f.b.regs[kLinkLevels/4]&31)==(lanes==4?5:lanes==2?8:14));
        f.b.regs[0x228/4]|=0x40000; f.original[0x228/4]|=0x40000; // concurrent VSC bit
        f.finish();
    }
    for (unsigned i=0;i<16;i++) {
        Fixture f;
        if (i==0) f.l.selected=2;
        if (i==1) f.l.sst=false;
        if (i==2) f.l.hpd=false;
        if (i==3) f.l.video=false;
        if (i==4) f.b.granted=false;
        if (i==5) f.e[132]^=1;
        if (i==6) f.b.regs[0x200/4]|=1;
        if (i==7) f.b.regs[0x228/4]|=2;
        if (i==8) f.l.trained.lanes=2;
        if (i==9) f.b.clock=false;
        if (i==10) f.b.regs[kLinkMainlinkReady/4]=~0u;
        if (i==11) f.l.generation++;
        if (i==12) f.region.size-=1;
        if (i==13) f.region.iova+=4;
        if (i==14) f.region.iova+=playbackBytes;
        if (i==15) f.l.trained.rateKhz=0;
        assert(!f.start() && !f.b.held && !f.b.writes && !f.next());
        if (i<=5 || i==9 || i>=11) assert(!f.b.reads);
    }
    puts("RBR to HBR3, 1/2/4 lanes, shared field preservation and refusal paths passed");
}
void testFaults() {
    Fixture base;
    base.open();
    const auto stores=base.b.writes;
    assert(stores==15);
    base.finish();
    {
        Fixture f;
        Graph g{};
        Packet p{};
        assert(g.init(f.region,1));
        for (unsigned i=0;i<g.seq.count;i++) {
            auto build=g.seq.steps[i].build;
            const auto n=build(&g.seq,p.data,sizeof(p.data),123);
            assert(n && n<=512 && build(&g.seq,p.data,n-1,123)==0);
        }
    }
    for (unsigned i=1;i<=stores;i++) {
        for (unsigned fault=0;fault<2;fault++) {
            Fixture f;
            if (fault) f.b.cancel=i; else f.b.drop=i;
            f.open(10);
            assert(f.next() && word(f.tx,5)==AR_OP_MEM_UNMAP);
            assert(f.reply(f.tx));
            f.finish(true);
        }
    }
    for (unsigned i=0;i<12;i++) {
        Fixture f;
        f.open(i);
        assert(f.next() && f.reply(f.tx,1));
        f.finish(true);
        Fixture unplug;
        unplug.open(i);
        assert(unplug.next());
        unplug.b.connected=false;
        assert(!unplug.next()); // outstanding command must be accounted for first
        assert(unplug.reply(unplug.tx));
        unplug.finish(true);
    }
    {
        Fixture f;
        f.open(); assert(f.next());
        auto reads=f.b.reads, written=f.b.writes;
        f.b.generation++;
        for (unsigned i=0;i<7;i++) if (f.next()) assert(f.reply(f.tx));
        assert(f.ep.state()==Phase::blocked && f.b.held);
        assert(f.b.reads==reads && f.b.writes==written);
        f.b.generation--; // the original cleanup lease is accessible again
        f.finish(true);
    }
    {
        Fixture f;
        f.open(); assert(f.next());
        f.now+=501;
        assert(!f.next() && f.ep.failure()==Error::timeout);
        f.finish(true);
    }
    {
        Fixture f;
        f.open(); assert(f.next());
        f.b.clock=false;
        const auto reads=f.b.reads;
        for (unsigned j=0;j<7;j++) if(f.next()) assert(f.reply(f.tx));
        assert(f.ep.state()==Phase::blocked && f.b.reads==reads && f.b.held);
        f.b.clock=true;
        f.finish(true);
    }
    {
        Fixture f;
        f.open(); assert(f.next());
        f.b.regs[kLinkMainlinkReady/4]=0;
        f.original[kLinkMainlinkReady/4]=0;
        assert(f.next() && word(f.tx,5)==AR_OP_GRAPH_STOP && !(f.b.regs[0x200/4]&1));
        assert(f.reply(f.tx)); f.finish(true);
    }
    {
        Fixture f;
        f.open(); f.b.cleanOK=false;
        assert(!f.next() && f.ep.failure()==Error::dma);
        f.finish(true);
    }
    {
        Fixture f;
        f.open(); assert(f.next() && f.reply(f.tx,1));
        f.finish(true);
    }
    {
        Fixture f;
        f.open();
        f.ep.stop();
        f.b.drop=f.b.writes+1; // disable write fails, retry after readback
        assert(f.next() && f.reply(f.tx));
        f.finish();
    }
    {
        Fixture f;
        f.open(7);
        assert(f.next() && word(f.tx,5)==AR_OP_MEM_MAP);
        f.now+=5000;
        for (unsigned j=0;j<5;j++) if (f.next()) assert(f.reply(f.tx));
        assert(f.ep.state()==Phase::blocked && f.ep.needsDspRecovery());
        assert(!f.ep.recovered() && !f.start() && f.b.held);
        f.b.reset=true;
        assert(f.ep.recovered() && !f.b.held && f.b.failed);
    }
    {
        Fixture f;
        f.open(); assert(f.next());
        f.ep.stop();
        assert(f.next() && word(f.tx,5)==AR_OP_GRAPH_STOP && f.reply(f.tx,1));
        assert(!f.next() && f.ep.state()==Phase::blocked && f.b.held && f.b.regs==f.original);
        assert(!f.next() && !f.ep.recovered()); // no speculative DMA unmap
        f.b.reset=true;
        assert(f.ep.recovered() && !f.b.held);
    }
    puts("15 dropped stores, 15 link revocations, 12 DSP rejections, 12 unplug points, clock loss and recovery passed");
}
struct Platform {
    Board &b;
    bool current(uint64_t video,uint64_t dsp) {return video==b.generation && dsp==91 && b.connected;}
    bool linkClocked(uint64_t video) {return b.clock && b.generation==video;}
    uint32_t rd(uint64_t a) {return b.rd(a);}
    void wr(uint64_t a,uint32_t v) {b.wr(a,v);}
    bool clean(const void *p,unsigned n) {return b.clean(p,n);}
    bool dspGone(uint64_t dsp) {return dsp==91 && b.reset;}
};
void testOwner() {
    Fixture f;
    Platform hw{f.b};
    Output<Platform> driver(hw);
    Resources r{f.l,f.e.data(),f.e.size(),91,f.memory.data(),true,true,true,true};
    for(auto flag:{&Resources::dpHeld,&Resources::pcmMapped,&Resources::awake,&Resources::playbackExclusive}) {
        auto denied=r; denied.*flag=false;
        assert(!driver.start(denied,f.b.source(),50,false) && !f.b.reads);
    }
    Packet stale{};
    for(unsigned pass=0;pass<8;pass++) {
        f.b.held=true;
        ++r.link.generation; ++f.b.generation;
        assert(driver.start(r,f.b.source(),50,false));
        assert(!driver.start(r,f.b.source(),50,false));
        for(unsigned i=0;i<12;i++) {
            assert(driver.next(f.tx,++f.now,80));
            assert(f.acknowledge(driver,f.tx));
        }
        assert(driver.next(f.tx,++f.now,99) && word(f.tx,5)==AR_OP_WRITE);
        if (pass) assert(!f.acknowledge(driver,stale));
        stale=f.tx;
        assert(!driver.withdraw());
        for (unsigned i=0;i<8 && driver.state()!=Phase::idle;i++) {
            if (driver.next(f.tx,++f.now,100)) {
                assert(word(f.tx,5)!=AR_OP_WRITE && f.acknowledge(driver,f.tx));
            }
        }
        assert(driver.state()==Phase::idle && driver.withdraw() && f.b.regs==f.original);
        f.b.held=false;
    }
    assert(f.b.stops==8);
    puts("Standalone output ownership, route cancellation, stale DMA replies and eight reconnects passed");
}
int main() {
    testEdid(); testDisplay(); testTransport(); testFaults(); testOwner();
}
