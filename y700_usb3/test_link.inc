// SPDX-License-Identifier: BSD-2-Clause-Patent
struct LinkBoard : Board {
    using Board::Board;
    uint32_t words[kXhciBytes/4]={};
    unsigned queries=0;
    uint32_t rd(uint64_t pa) {
        if(pa>=kXhci && pa<kXhci+kXhciBytes) {
            assert(held && prtcap(m.gctl)==kPrtcapHost && (pa&3)==0);
            ++queries;
            return words[(pa-kXhci)/4];
        }
        return Board::rd(pa);
    }
};
void testLink() {
    Model m;
    LinkBoard b(m);
    HostSession<LinkBoard> host(b);
    auto r=route(2); Session s;
    assert(r.session(s,15,1,true,true,2));
    assert(host.enter(r,15,1,0,2,true,HostPolicy{}));
    Xhci x{};
    x.sane=x.walked=true; x.xecp=0x100; x.maxPorts=2;
    x.dbOff=0x1000;x.rtsOff=0x2000;x.capLength=0x20;x.hciVersion=0x110;
    auto w=b.words;
    w[8]=1;
    w[256]=0x02000402;w[257]=0x20425355;w[258]=0x101;
    w[260]=0x03100002;w[261]=0x20425355;w[262]=0x102;
    auto &p=w[(0x20+0x410)/4];
    LinkWatch watch;
    auto sample=[&](unsigned t){return watch.poll(host,x,s,t);};
    p=0x0e2802a0;
    assert(sample(10)==Rate::unknown);
    p=kPortPp|3|(5<<10);
    assert(sample(11)==Rate::unknown && sample(12)==Rate::unknown && sample(31)==Rate::gen2);
    p|=1<<5; assert(sample(32)==Rate::gen2);
    p|=kPortPr;assert(sample(33)==Rate::unknown);
    p=kPortPp|3|(4<<10);
    assert(sample(50)==Rate::unknown && sample(70)==Rate::gen1);
    p|=kPortOca;assert(sample(71)==Rate::unknown);
    watch={};w[262]|=1u<<28;w[264]=(10000u<<16)|0x4127u; // 10,000 Mbit/s, PSIV 7
    p=kPortPp|3|(7<<10);
    assert(sample(80)==Rate::unknown && sample(100)==Rate::gen2);
    watch={};w[264]=(5u<<16)|0x135u;
    p=kPortPp|3|(5<<10);
    assert(sample(120)==Rate::unknown && sample(140)==Rate::gen1);
    w[9]=kUsbStsHalted;assert(sample(155)==Rate::unknown);w[9]=0;
    w[260]=0x03200002;
    w[264]=(10u<<16)|0x4135u;
    auto &lanes=w[(0x20+0x418)/4];
    lanes=0x220000;
    assert(sample(156)==Rate::unknown && sample(176)==Rate::unknown);
    lanes=0x110000;
    assert(sample(180)==Rate::unknown && sample(200)==Rate::gen2);
    w[8]|=kUsbCmdHcrst;
    assert(sample(220)==Rate::unknown);
    w[8]=1;
    w[258]=0x102; // USB 2 and SS claim the same port
    assert(sample(240)==Rate::unknown && !watch.table.port);
    w[258]=0x101;
    w[260]|=4<<8;assert(sample(250)==Rate::unknown && !watch.table.port);
    w[260]=0x03100002; w[262]|=2u<<28;w[265]=w[264];
    assert(sample(260)==Rate::unknown && !watch.table.port);
    x.xecp=kXhciBytes/4-1;w[x.xecp]=0x03100002;
    assert(sample(270)==Rate::unknown);
    b.gate=false;
    auto before=b.queries;
    assert(sample(280)==Rate::unknown && b.queries==before);
    b.gate=true;
    assert(host.leave());
    assert(sample(290)==Rate::unknown && b.queries==before);
    std::puts("Y700 link: negotiated Gen1 / Gen2, PSI overrides, link states, power loss, malformed caps passed");
}
