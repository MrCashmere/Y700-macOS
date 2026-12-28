// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "panel_model.inc"

namespace win = y700window;
struct Pool {
    bool pinned=false, failSecond=false, invalid=false;
    unsigned allocations=0, releases=0;
    uint64_t pa(unsigned i,unsigned j) {
        return 0x940000000ull + (uint64_t(i)<<28) + 8192ull*j; // deliberately fragmented
    }
    bool allocate(unsigned i,unsigned n,uint64_t *pages) {
        if (i && failSecond) return false;
        ++allocations;
        pinned=true;
        for (unsigned j=0; j<n; ++j) pages[j]=pa(i,j);
        if (invalid) pages[n/2]=kSplash;
        return true;
    }
    void release() { CHECK(pinned); ++releases; pinned=false; }
};

static void exercise(bool second) {
    Rig r;
    if (second) {
        r.smmu.regs[sm::cbarOffset(r.smmu.bank)]=5;
        r.m=surveySmmu(2,[&](uint32_t off){return r.smmu.rd(off);});
    }
    CHECK(r.ready() && r.f.tables.stage == (second ? sm::Stage::s2 : sm::Stage::s1));
    auto &f=r.f;
    Pool pool;
    CHECK(!f.dpOpen(pool,1920,1080) && !pool.pinned);
    for (uint64_t a=kSplash; a<kSplash+kSplashBytes; a+=4096) {
        auto w=sm::lookup(f.tables,uint32_t(a));
        CHECK(w.ok && w.pa==a);
    }
    FakeSurface desk(0x8e0000000ull,23445504);
    auto q=req(&desk,7680,y700frame::kUbwc);
    q.planes=1;
    FakeSurface cursorImage(0x8f0000000ull,64ull*256);
    q.cursor=curReq(&cursorImage,930,600);
    CHECK(f.request(q,true)==kSm8750DpuFlipShown);
    const auto scan = f.current;
    constexpr unsigned panelPages=sm::kCursorL3FirstPage+sm::kCursorSlots*sm::kCursorL3PerSlot;
    const auto previous = std::vector<uint64_t>(r.ram.cpu.begin(),r.ram.cpu.begin()+panelPages*512);
    for (unsigned width : {2560u,3840u}) {
        unsigned height=width*9/16;
        const auto image=y700frame::native(width,height);
        CHECK(image.bytes==(width==2560 ? 14819328 : 33316864));
        const unsigned n=unsigned((image.bytes+win::cursorBytes)/4096);
#ifdef Y700_TM03
        // Fail setup and its rollback. The same pool must be remappable
        // after sync recovers, but never on a different route or raster.
        for (unsigned fault=0; fault<5; ++fault) {
            const auto released=pool.releases;
            pool.invalid=fault==1;
            pool.failSecond=fault==2;
            r.smmu.syncStuck=fault<3;
            r.smmu.dropReg=fault==3 ? r.smmu.cb()+sm::kTlbiAll :
                            fault==4 ? r.smmu.cb()+sm::kTlbSync : ~0u;
            for (unsigned retry=0; retry<3; ++retry)
                CHECK(!f.dpOpen(pool,width,height) && f.dpHeld && pool.pinned &&
                      !f.dpPages && pool.releases==released);
            pool.invalid=pool.failSecond=r.smmu.syncStuck=false;
            r.smmu.dropReg=~0u;
            auto &s2cr=r.smmu.regs[sm::s2crOffset(f.plan.group)];
            const auto writes=r.smmu.writes.size();
            CHECK(!f.dpOpen(pool,width==2560?3840:2560,width==2560?2160:1440));
            s2cr^=1u<<24;
            CHECK(!f.dpOpen(pool,width,height) && pool.pinned && r.smmu.writes.size()==writes);
            s2cr^=1u<<24;
            CHECK(f.dpOpen(pool,width,height) && f.dpPages==n && pool.releases==released);
            if (f.dpPages!=n) return;
            for (unsigned i=0; i<2; ++i) {
                uint64_t pa=0;
                CHECK(r.smmu.translate(win::base(i),&pa) && pa==pool.pa(i,0));
                CHECK(!sm::lookup(f.tables,win::base(i)+(n+sm::kGuardPages)*4096).ok);
            }
            CHECK(f.dpClose(pool) && pool.releases==released+1 && !pool.pinned && !f.dpHeld);
        }
        printf("PASS DP S%u %ux%u copy pool retry after five setup and TLB failures\n",
               second?2:1,width,height);
#endif
        const auto alloc=pool.allocations;
        CHECK(f.dpOpen(pool,width,height) && f.dpHeld && pool.pinned && f.dpPages==n);
        CHECK(f.dpOpen(pool,width,height) && pool.allocations==alloc+2);
#ifdef Y700_TM03
        CHECK(f.dpWindowLive(win::first,width,height));
        CHECK(!f.dpWindowLive(win::first+4096,width,height));
        CHECK(!f.dpWindowLive(win::direct(0),width,height));
        CHECK(!f.dpWindowLive(win::first,width==2560?3840:2560,width==2560?2160:1440));
#endif
        CHECK(r.ram.coherent() && sameTarget(scan,f.current));
        CHECK(std::equal(previous.begin(),previous.end(),r.ram.cpu.begin()));
        for (unsigned i=0; i<2; ++i) {
            uint64_t pa=0;
            for (unsigned j=0; j<n+sm::kGuardPages; ++j) {
                const auto want=j<n ? pool.pa(i,j) : f.guardPa+(j-n)*4096;
                CHECK(f.dpPtes(i)[j]==sm::pageDesc(f.tables.stage,want,false));
                CHECK(r.smmu.translate(win::base(i)+4096*j+4095,&pa) && pa==want+4095);
            }
            CHECK(!sm::lookup(f.tables,win::base(i)+(n+sm::kGuardPages)*4096).ok);
        }
        CHECK(f.dpClose(pool) && !pool.pinned && !f.dpHeld && r.smmu.tlb.empty());
        CHECK(!sm::lookup(f.tables,win::first).ok && !sm::lookup(f.tables,win::base(1)).ok);
        FakeSurface producer(0x960000000ull,image.bytes+8192);
        const win::Source src{&producer,&producer,4096};
        using Pin=win::Pin;
        CHECK(f.dpPin(width,height,0,{&producer,&desk,0})==Pin::copy);
        for (uint64_t offset : {1ull,12288ull,UINT64_MAX-4095ull})
            CHECK(f.dpPin(width,height,0,{&producer,&producer,offset})==Pin::copy);
        producer.mapFails=true;
        CHECK(f.dpPin(width,height,0,src)==Pin::copy);
        producer.mapFails=false;
        r.hw.failCleanBytes=image.bytes;
        CHECK(f.dpPin(width,height,0,src)==Pin::copy);
        r.hw.failCleanBytes=0;
        CHECK(!producer.refs && !producer.uses && !f.dpPinned());
#ifdef Y700_TM03
        r.smmu.syncStuck=true;
        CHECK(f.dpPin(width,height,0,src)==Pin::retained);
        CHECK(producer.refs==1 && producer.uses==1 && f.dpPinned());
        CHECK(f.dpPin(width,height,0,src)==Pin::blocked);
        CHECK(!f.dpUnpin(0) && producer.refs==1 && producer.uses==1);
        r.smmu.syncStuck=false;
        CHECK(f.dpUnpin(0) && !f.dpPinned() && !producer.refs && !producer.uses);
        CHECK(!sm::lookup(f.tables,win::direct(0)).ok && r.ram.coherent());
#endif
        CHECK(f.dpPin(width,height,0,src)==Pin::ready && !pool.pinned);
        CHECK(f.dpPin(width,height,0,src)==Pin::blocked);
        CHECK(f.dpPin(width,height,1,src)==Pin::ready && producer.refs==2 && producer.uses==2);
        CHECK(f.dpOpen(pool,width,height) && f.dpClose(pool) && f.dpPinned());
        for (unsigned i=0; i<2; ++i) {
            const unsigned pixels=unsigned(image.bytes/4096);
            uint64_t pa=0;
            for (unsigned j=0; j<pixels+sm::kGuardPages; ++j) {
                const uint64_t want=j<pixels ? producer.pages[j+1] : f.guardPa+(j-pixels)*4096;
                CHECK(f.dpPtes(win::count+i)[j]==sm::pageDesc(f.tables.stage,want,false));
                CHECK(r.smmu.translate(win::direct(i)+4096*j,&pa) && pa==want);
            }
            CHECK(!sm::lookup(f.tables,win::direct(i)+(pixels+sm::kGuardPages)*4096).ok);
#ifdef Y700_TM03
            const auto writes=r.smmu.writes.size();
            auto &route=r.smmu.regs[sm::s2crOffset(f.plan.group)];
            CHECK(f.dpWindowLive(win::direct(i),width,height));
            for (unsigned offset : {0u,pixels-1,pixels}) {
                auto &entry=f.dpPtes(win::count+i)[offset];
                const auto saved=entry;
                entry=0;
                CHECK(!f.dpWindowLive(win::direct(i),width,height));
                entry=saved;
            }
            route^=1u<<24;
            CHECK(!f.dpWindowLive(win::direct(i),width,height));
            CHECK(!f.dpUnpin(i) && producer.uses==2-int(i) && producer.refs==producer.uses);
            CHECK(r.smmu.writes.size()==writes && sm::lookup(f.tables,win::direct(i)).ok);
            route^=1u<<24;
#endif
            r.smmu.syncStuck=true;
            CHECK(!f.dpUnpin(i) && producer.uses==2-int(i) && producer.refs==producer.uses);
            r.smmu.syncStuck=false;
            CHECK(f.dpUnpin(i) && !sm::lookup(f.tables,win::direct(i)).ok);
        }
        CHECK(!producer.refs && !producer.uses && !f.dpPinned() && r.ram.coherent());
        CHECK(std::equal(previous.begin(),previous.end(),r.ram.cpu.begin()));
        printf("PASS DP S%u %ux%u row %u flags %llu pair %llu bytes, %u pages/slot + guard, panel unchanged\n",
               second?2:1,width,height,image.pitch,(unsigned long long)image.flagsBytes,n*8192ull,n);
    }
    auto &cb=r.smmu.regs;
    const auto root=r.smmu.cb()+sm::kTtbr0Lo, smr=sm::smrOffset(f.plan.group);
    for (auto reg : {root,smr,sm::s2crOffset(f.plan.group),r.smmu.cb()+sm::kTcr,r.smmu.cb()+sm::kFsr}) {
        cb[reg]^=4;
        CHECK(!f.dpOpen(pool,3840,2160) && !pool.pinned);
        cb[reg]^=4;
    }
#ifdef Y700_TM03
    // The same CB index can still cover a different set of streams.
    for (unsigned fault=0; fault<3; ++fault) {
        const uint32_t reg = fault==0 ? smr : fault==1 ? sm::s2crOffset(f.plan.group) : r.smmu.cb()+sm::kSctlr;
        const uint32_t change = fault==0 ? 4u<<16 : fault==1 ? 1u<<24 : sm::kSctlrCfie;
        CHECK(f.dpOpen(pool,2560,1440));
        const auto writes=r.smmu.writes.size();
        const auto releases=pool.releases;
        cb[reg]^=change;
        CHECK(!f.dpBankLive() && !f.dpOpen(pool,2560,1440));
        CHECK(!f.dpClose(pool) && f.dpHeld && pool.pinned && pool.releases==releases);
        CHECK(r.smmu.writes.size()==writes && sm::lookup(f.tables,win::first).ok);
        cb[reg]^=change;
        // Explicit close is terminal even if its first attempt failed.
        CHECK(!f.dpOpen(pool,2560,1440) && pool.pinned && r.smmu.writes.size()==writes);
        CHECK(f.dpClose(pool) && pool.releases==releases+1 && !pool.pinned);
    }
    printf("PASS DP S%u same bank, changed SMR/S2CR/SCTLR rejected, leases retained until retry\n",second?2:1);
#endif
    pool.invalid=true;
    CHECK(!f.dpOpen(pool,3840,2160) && !pool.pinned);
    pool.invalid=false;
    pool.failSecond=true;
    CHECK(!f.dpOpen(pool,3840,2160) && !pool.pinned && !sm::lookup(f.tables,win::first).ok);
    pool.failSecond=false;
    r.smmu.syncStuck=true;
    CHECK(!f.dpOpen(pool,3840,2160) && f.dpHeld && pool.pinned && !f.dpPages);
    r.smmu.syncStuck=false;
    CHECK(f.dpClose(pool) && !pool.pinned);
    CHECK(f.dpOpen(pool,3840,2160));
    FakeSurface borrowed(0x960000000ull,33316864);
    CHECK(f.dpPin(3840,2160,0,{&borrowed,&borrowed,0})==win::Pin::ready);
#ifdef Y700_TM03
    r.smmu.fault(win::direct(0),3,2);
    const auto reads=r.hw.syndromeReads;
    if (second) CHECK(!f.dpWindowLive(win::direct(0),3840,2160));
#else
    cb[r.smmu.cb()+sm::kFsr]=2;
#endif
    f.watch();
#ifdef Y700_TM03
    CHECK(!f.dpWindowLive(win::direct(0),3840,2160));
    CHECK(r.hw.said("window=direct0") && r.hw.syndromeReads==reads+3);
    CHECK((cb[r.smmu.cb()+sm::kFsr]&sm::kFsrFaults) && borrowed.uses==1 && borrowed.refs==1);
#endif
    CHECK(f.dpHeld && f.dpDeferredStop && f.smmuOn && f.state==State::failed && pool.pinned);
    uint64_t pa=0;
    CHECK(r.smmu.translate(win::first,&pa) && pa==pool.pa(0,0));
    CHECK(f.dpClose(pool) && !pool.pinned && !f.dpHeld && f.smmuOn && borrowed.uses==1);
#ifdef Y700_TM03
    // Lose the restore write after the final direct mapping has retired.
    r.smmu.ignoreTtbr=true;
    CHECK(!f.dpUnpin(0) && !borrowed.uses && !borrowed.refs && f.smmuOn);
    CHECK(f.dpDeferredStop && !f.dpUnpin(0) && !f.dpClose(pool));
    const auto pendingWrites=r.smmu.writes.size();
    cb[smr]^=4u<<16;
    CHECK(!f.dpClose(pool) && f.dpDeferredStop && r.smmu.writes.size()==pendingWrites);
    cb[smr]^=4u<<16;
    r.smmu.ignoreTtbr=false;
    const auto writes=r.smmu.writes.size();
    for (auto offset : {root,smr,sm::s2crOffset(f.plan.group)}) {
        cb[offset]^=4;
        CHECK(!f.dpClose(pool) && f.dpDeferredStop && r.smmu.writes.size()==writes);
        cb[offset]^=4;
    }
    r.smmu.syncStuck=true;
    CHECK(!f.dpClose(pool) && f.dpDeferredStop);
    r.smmu.syncStuck=false;
    CHECK(f.dpClose(pool) && !f.dpDeferredStop && !f.smmuOn && r.smmu.onlyBankWrites());
    CHECK(cb[root]==f.found.ttbr0lo && cb[root+4]==f.found.ttbr0hi);
    const auto done=r.smmu.writes.size();
    CHECK(f.dpClose(pool) && f.dpUnpin(0) && r.smmu.writes.size()==done);
    printf("PASS DP S%u retry after lost bank restore and TLB timeout, changed route refused\n",second?2:1);
#else
    CHECK(f.dpUnpin(0) && !borrowed.uses && !f.smmuOn && r.smmu.onlyBankWrites());
#endif
}
#ifdef Y700_TM03
// A second observer must still reject the bank. MULTI does not replace the
// first fault's syndrome, and only the normal stop path may acknowledge it.
static void faultWindows() {
    Rig r;
    CHECK(r.ready());
    auto &f=r.f;
    Pool pool;
    CHECK(f.dpOpen(pool,2560,1440));
    auto &regs=r.smmu.regs;
    const auto cb=r.smmu.cb();
    const auto writes=r.smmu.writes.size();
    auto sample=[&](uint32_t lo,uint32_t hi,const char *window) {
        const auto reads=r.hw.syndromeReads;
        r.hw.notes.clear();
        r.smmu.fault(lo,3,2);
        regs[cb+sm::kFarHi]=hi;
        CHECK(!f.dpWindowLive(win::first,2560,1440));
        CHECK(r.hw.said(window) && r.hw.said("fsynr0 00000003"));
        r.smmu.fault(sm::kWindowBase,1,4);
        CHECK(!f.dpOpen(pool,2560,1440) && (f.fsr() & sm::kFsrFaults));
        CHECK(r.hw.syndromeReads==reads+3 && r.hw.notes.size()==1);
        CHECK(regs[cb+sm::kFsr]==(2u|(1u<<31)) && r.smmu.writes.size()==writes);
        // Model the next clean observation between independent syndromes.
        regs[cb+sm::kFsr]=0;
        CHECK(f.dpWindowLive(win::first,2560,1440));
    };
    sample(sm::kWindowBase-1,0,"window=unknown");
    sample(sm::kWindowBase,0,"window=panel");
    sample(sm::slotIova(sm::kSlots)-1,0,"window=panel");
    sample(sm::kCursorWindowBase,0,"window=cursor");
    sample(win::first-1,0,"window=cursor");
    sample(win::first,0,"window=copy0");
    sample(win::base(1)-1,0,"window=copy0");
    sample(win::base(1),0,"window=copy1");
    sample(win::direct(0),0,"window=direct0");
    sample(win::direct(1),0,"window=direct1");
    sample(0x2a7fffff,0,"window=direct1");
    sample(0x2a800000,0,"window=unknown");
    sample(win::first,1,"window=unknown");
    sample(~0u,~0u,"window=unknown");
    CHECK(f.panelFaults==4 && f.dpFaults==6 && f.unknownFaults==4);
    r.hw.notes.clear();
    const auto reads=r.hw.syndromeReads;
    regs[cb+sm::kFsr]=~0u;
    CHECK(!f.dpWindowLive(win::first,2560,1440) && f.fsr()==~0u);
    CHECK(r.hw.syndromeReads==reads && r.hw.notes.empty() && r.smmu.writes.size()==writes);
    regs[cb+sm::kFsr]=0;
    CHECK(f.dpClose(pool));
}

static void separateTables() {
    // The descriptor can exist even when getPhysicalSegment or the
    // subsequent overlap / managed-page check rejects it before publication.
    for (auto pa : {0x8c3001000ull,0x8c1000000ull,0x8c2000000ull,0xb00000000ull}) {
        Rig rejected;
        rejected.hw.dpTablePa=pa;
        CHECK(rejected.ready() && !rejected.f.tables.dpCpu && !rejected.f.tables.dpPa);
        CHECK(!rejected.hw.dpTableMemory && !rejected.ram.dp && rejected.hw.descriptor.releases==1);
        CHECK(!rejected.hw.dpRam.cleans && !sm::lookup(rejected.f.tables,win::first).ok);
    }
    Rig shortRoot;
    shortRoot.hw.tableBudget=145;
    CHECK(!shortRoot.ready() && !shortRoot.f.smmuOn && !shortRoot.ram.dp && shortRoot.smmu.writes.empty());
    Rig low;
    low.hw.tableBudget=146;
    const bool ready=low.ready();
    CHECK(ready);
    CHECK(!low.hw.dpTableMemory && !low.hw.descriptor.releases);
    if (ready) {
        Pool pool;
        FakeSurface desk(0x8e0000000ull,7616*3040), producer(0x960000000ull,14819328);
        auto q=req(&desk,7616);
        CHECK(low.f.request(q,true)==kSm8750DpuFlipShown);
        const auto writes=low.smmu.writes.size();
        CHECK(!low.ram.dp && !low.f.dpOpen(pool,2560,1440) && !pool.allocations);
        CHECK(!low.f.dpInstall(0,1));
        CHECK(low.f.dpPin(2560,1440,0,{&producer,&producer,0})==win::Pin::blocked);
        CHECK(!producer.uses && !producer.refs && !low.f.dpWindowLive(win::first,2560,1440));
        CHECK(low.smmu.writes.size()==writes && low.f.dpClose(pool) && low.f.dpUnpin(0));
        for (unsigned i=0;i<win::total*win::l3;++i)
            CHECK(!low.f.tables.page(sm::kL2Page)[(win::first>>21)+i]);
        low.f.revert("test");
        CHECK(!desk.refs);
    }
    Rig full;
    CHECK(full.ready() && full.ram.cpu.size()==146*512 && full.ram.dp && full.hw.dpRam.cpu.size()==68*512);
    CHECK(full.hw.dpTableMemory && !full.hw.descriptor.releases);
    auto &f=full.f;
    const unsigned n=win::ptes-sm::kGuardPages;
    std::fill_n(f.pages,n,0x960000000ull);
    CHECK(!f.dpInstall(win::total,n) && !f.dpInstall(win::total-1,n+1));
    CHECK(f.dpInstall(win::total-1,n) && full.ram.coherent());
    const auto last=win::base(win::total)-1;
    uint64_t pa=0;
    CHECK(full.smmu.translate(last,&pa) && pa==f.guardPa+16383);
    CHECK(sm::lookup(f.tables,last).pa==pa && !sm::lookup(f.tables,last+1).ok);
}

// A boot bank that was enabled must not be re-enabled with a partial root.
static void restoreEnabled() {
    BootTables boot;
    for (uint64_t block : {2u,3u}) boot.mem[0x9e000000+block*8]=(block<<30)|0x401;
    Rig r(0,0x1e5);
    r.smmu.boot=&boot;
    const uint32_t cb=r.smmu.cb();
    auto &regs=r.smmu.regs;
    regs[cb+sm::kTcr]=32;
    regs[cb+sm::kTcr2]=0x38005;
    regs[cb+sm::kTtbr0Lo]=0x9e000000;
    regs[cb+sm::kTtbr0Hi]=0x50000;
    r.m=surveySmmu(2,[&](uint32_t off){return r.smmu.rd(off);});
    CHECK(r.ready(true));
    Pool pool;
    auto &f=r.f;
    CHECK(f.dpOpen(pool,2560,1440));
    CHECK(!f.smmuStop("test") && f.dpDeferredStop);
    FakeSurface late(0x960000000ull,14819328);
    const auto beforePin=r.smmu.writes.size();
    CHECK(!f.dpOpen(pool,2560,1440));
    CHECK(f.dpPin(2560,1440,0,{&late,&late,0})==win::Pin::blocked);
    CHECK(!late.uses && !late.refs && r.smmu.writes.size()==beforePin);
    if (f.dpPinned()) return;
    puts("PASS DP deferred bank stop refuses new direct and copy mappings without writes");
    r.smmu.dropReg=cb+sm::kTtbr0Hi;
    CHECK(!f.dpClose(pool) && !f.dpHeld && f.dpDeferredStop && pool.releases==1);
    CHECK(!(regs[cb]&sm::kSctlrM) && regs[cb+sm::kTtbr0Hi]!=f.found.ttbr0hi);
    for (auto reg : {sm::kTlbiAll,sm::kTlbSync}) {
        r.smmu.dropReg=cb+reg;
        CHECK(!f.dpClose(pool) && f.dpDeferredStop && !(regs[cb]&sm::kSctlrM));
    }
    r.smmu.dropReg=~0u;
    CHECK(f.dpClose(pool) && !f.dpDeferredStop && !f.smmuOn && pool.releases==1);
    CHECK(regs[cb]==f.found.sctlr && regs[cb+sm::kTtbr0Hi]==f.found.ttbr0hi);
    r.hw.advance(9000);
    CHECK(r.dpu.lastFetch[0]==kSplash && r.smmu.onlyBankWrites());
    puts("PASS DP enabled boot bank, missing TTBR high or TLB writes, single release and splash fetch");
}
#endif
int main() {
#ifdef Y700_TM03
    for (auto reg : {sm::smrOffset(5),sm::s2crOffset(5)}) {
        Rig r;
        const auto mask = reg==sm::smrOffset(5) ? 4u<<16 : 1u<<24;
        r.smmu.regs[reg]^=mask;
        CHECK(!r.ready() && r.smmu.writes.empty() && r.hw.said("route changed since survey"));
    }
    restoreEnabled();
    faultWindows();
    separateTables();
#endif
    exercise(false);
    exercise(true);
    return failures ? 1 : 0;
}
