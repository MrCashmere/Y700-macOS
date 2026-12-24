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
    const auto previous = std::vector<uint64_t>(r.ram.cpu.begin(),r.ram.cpu.begin()+sm::kDpFirstPage*512);
    for (unsigned width : {2560u,3840u}) {
        unsigned height=width*9/16;
        const auto image=y700frame::native(width,height);
        CHECK(image.bytes==(width==2560 ? 14819328 : 33316864));
        const unsigned n=unsigned((image.bytes+win::cursorBytes)/4096);
        const auto alloc=pool.allocations;
        CHECK(f.dpOpen(pool,width,height) && f.dpHeld && pool.pinned && f.dpPages==n);
        CHECK(f.dpOpen(pool,width,height) && pool.allocations==alloc+2);
        CHECK(!f.dpOpen(pool,width==2560?3840:2560,width==2560?2160:1440));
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
            r.smmu.syncStuck=true;
            CHECK(!f.dpUnpin(i) && producer.uses==2-int(i) && producer.refs==producer.uses);
            r.smmu.syncStuck=false;
            CHECK(f.dpUnpin(i) && !sm::lookup(f.tables,win::direct(i)).ok);
        }
        CHECK(!producer.refs && !producer.uses && !f.dpPinned() && r.ram.coherent());
        CHECK(std::equal(previous.begin(),previous.end(),r.ram.cpu.begin()));
        printf("PASS DP S%u %ux%u row %u flags %llu pair %llu bytes, %u pages/slot + guard, panel unchanged\n",
               second?2:1,width,height,image.pitch,image.flagsBytes,n*8192ull,n);
    }
    auto &cb=r.smmu.regs;
    const auto root=r.smmu.cb()+sm::kTtbr0Lo, smr=sm::smrOffset(f.plan.group);
    for (auto reg : {root,smr,sm::s2crOffset(f.plan.group),r.smmu.cb()+sm::kTcr,r.smmu.cb()+sm::kFsr}) {
        cb[reg]^=4;
        CHECK(!f.dpOpen(pool,3840,2160) && !pool.pinned);
        cb[reg]^=4;
    }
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
    cb[r.smmu.cb()+sm::kFsr]=2;
    f.watch();
    CHECK(f.dpHeld && f.dpDeferredStop && f.smmuOn && f.state==State::failed && pool.pinned);
    uint64_t pa=0;
    CHECK(r.smmu.translate(win::first,&pa) && pa==pool.pa(0,0));
    CHECK(f.dpClose(pool) && !pool.pinned && !f.dpHeld && f.smmuOn && borrowed.uses==1);
    CHECK(f.dpUnpin(0) && !borrowed.uses && !f.smmuOn && r.smmu.onlyBankWrites());
}
int main() {
    exercise(false);
    exercise(true);
    return failures ? 1 : 0;
}
