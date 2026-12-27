// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Run the external GOP against the worker, port callbacks and FSA lease in test_dp_stop.py.
#include "GopCompose.h"
#include "GopRefresh.h"
#include <type_traits>
#include <vector>

namespace IOMFB { using RefreshTimingAttributes = uint64_t; }
enum { kIOReturnSuccess, kIOReturnBusy, kIOReturnNotReady, kIOReturnBadArgument };
struct task {} client;
static const unsigned long long argument = 17;
struct IOMobileFramebufferLegacy {
    virtual int get_block_size(task *who, unsigned block, unsigned *size) {
        if (block == 0x41) return -1;
        assert(who == &client && block == 9 && size);
        *size = 1;
        return 21;
    }
    virtual int get_block(task *who, unsigned block, unsigned off, const unsigned long long *args,
                          unsigned count, unsigned char *out, unsigned long bytes) const {
        if (block == 0x41) return -1;
        assert(who == &client && block == 9 && off == 13 && args == &argument && count == 1 && bytes == 1);
        *out = 0x5a;
        return 22;
    }
};

template<class Service> struct NativeGopDisplay final : IOMobileFramebufferLegacy {
    using IOService = Service;
    using Job = gopcompose::Job;
    enum { kCurrentSwap, kSwapQueueFirst, kFenceQueueFirst };
    enum { kDisplayWidth, kDisplayHeight, kColorID = 100 };
    IOService *fExtDp;
    IOService *ensureExtDp() { return fExtDp; }
    struct IOMFBSwapIORequest {};
    IOMFBSwapIORequest *queues[3]{};
    uint32_t dims[2]{};
    template<class T> T &at(NativeGopDisplay *,unsigned i) {
        if constexpr (std::is_pointer_v<T>) return queues[i];
        else return dims[i];
    }
    gopcompose::InFlight<IOMFBSwapIORequest,4> fInFlight;
    gopcompose::Busy fBusy;
    gopcompose::Slot fSlot;
    gopcompose::Pipeline fPipe;
    IOLock *fCopyLock = this, *fSwapWaitLock = this;
    bool fCopyStop = false, fSwapWaitStopping = false, fDpuNightShift = false;
    bool fExternal = true, fExtOnline = false, fPlugged = false, fail = false;
    bool fExtDoubleBuffer = false, fExtTiled = false, fExtVblGate = false, fPackedLast = false;
    bool fExtFlipWanted = true, fExtFlipSymbol = true, fExtDamageWanted = true, fDamageAuditOff = false;
    bool fUnfinished = false;
    uint32_t fExtFront{}, fExtBack{}, fExtFlipStreak{}, fPanel{}, fExtPending{}, fExtDirect{}, fDamageMode{};
    uint32_t fSubmittingSwaps{}, fDpRequestedTiming = erhaidpext::kDefaultTimingId, fDpAppliedTiming{};
    uint32_t fRefreshHz = erhaidpext::kRefreshHz;
    mutable uint32_t fTimingAttributeCalls{};
    uint64_t fCalibratedPeriodAbs{}, fLinearContent{}, fLastShape{}, fVBLDue{}, fLastFullCompose{};
    struct { uint64_t v_width, v_height, v_rowBytes, v_depth; } fVideo{};
    std::vector<uint8_t> ram = std::vector<uint8_t>(erhaidpext::kMappingBytes);
    uint8_t *fExtBufs[2] = {ram.data(), nullptr}, *fScanout{}, *fScanoutTarget{};
    erhaidpext::Catalog fCatalog{};
    void nightShiftCall(const char *) { assert(false); }
    void queueRefresh(Job) { assert(false); }
    void swap_begin_gated() {}
    void setProperty(const char *,uint64_t,unsigned = 0) {}
    void PE_parse_boot_argn(const char *,void *,size_t) {}
    void hotPlug_notify(bool on) { assert(on == fPlugged); }
    static void nanoseconds_to_absolutetime(uint64_t ns, uint64_t *out) { *out = ns*3/125; }
    static bool iomfbSetDisplayRefreshProperties(NativeGopDisplay *gop) {
        uint64_t w[6]{};
        return gop->get_timing_attributes_gated(w,false) == 1;
    }
#define GOPLOG(...) ((void)0)
#include "ModeGop.inc"
#undef GOPLOG
};

template<class Service> static int testModes(Service &dp, uint8_t *pan) {
    using namespace sm8750dp;
    using namespace erhaidpext;
    NativeGopDisplay<Service> g;
    g.fExtDp = &dp;
    g.fCatalog = {0,1,kDefaultTimingId,{kTimings[0]}};
    assert(g.createDisplayAttributes());
    auto &base = static_cast<IOMobileFramebufferLegacy &>(g);
    unsigned size = 0;
    uint8_t b[46]{};
    assert(base.get_block_size(&client,9,&size)==21 && size==1);
    assert(base.get_block(&client,9,13,&argument,1,b,size)==22 && b[0]==0x5a);
    int failures = 0;
    auto check = [&](bool ok, const char *what) {
        if (!ok) { ++failures; fprintf(stderr,"FAIL %s (%u Hz)\n",what,g.fRefreshHz); }
    };
    check(!base.get_block_size(&client,0x41,&size) && size==44,"external 0x41 size");
    auto expect = [&](unsigned id, unsigned hz=0, bool only=false) {
        memset(b,0xa5,sizeof b);
        const uint32_t expected[11] = {0,100,id};
        const int rc = base.get_block(&client,0x41,0,nullptr,0,b+1,44);
        if (id) check(!rc && !memcmp(b+1,expected,44),"applied 0x41");
        else {
            check(rc==kIOReturnNotReady,"unconfirmed 0x41");
            for (auto byte : b) assert(byte==0xa5);
        }
        assert(b[0]==0xa5 && b[45]==0xa5);
        for (bool fixed : {true,false}) {
            uint64_t w[6];
            memset(w,0xa5,sizeof w);
            const int ok=g.get_timing_attributes_gated(w,fixed);
            if (!id) {
                check(!ok,fixed ? "stale fixed" : "stale range");
                if (!ok) for (auto word : w) assert(word==0xa5a5a5a5a5a5a5a5ull);
                continue;
            }
            const unsigned fast=fixed || only ? hz : 240, slow=fixed || only ? hz : 24, ceil=fixed ? 0 : slow-1;
            check(ok==1 && w[0]==(1ull<<32)/fast && w[1]==(1000000000ull/fast)*3/125 &&
                  w[2]==((1ull<<32)+ceil)/slow && w[3]==((1000000000ull+ceil)/slow)*3/125 &&
                  !w[4] && !w[5] && goprefresh::nextDeadline(0,17,w[1])==17+(1000000000ull/fast)*3/125,
                  fixed ? "fixed period" : "range");
        }
    };
    expect(0);
    EdidInfo edid{};
    for (uint8_t vic : {16,93,94,95}) edid.modes[edid.modeCount++]={edid_detail::vicTiming(vic),vic,true};
    const auto link=dp.bridge.trainedLink();
    y700dp::filterModes(edid,link);
    auto modes=buildDpExternalModes(edid,link,DpPixelFormat::Rgb8);
    // The bridge fixture already models this particular DSC admission.
    assert(modes.count==4 && qhd8::linkOk(link));
    modes.modes[modes.count++]=qhd8::target;
    auto connect = [&](const DpExternalModes &table) {
        dp.bridge.trained=table;
        dp.invalidate();
        dp.signal();
        dp.run();
        expect(0);
    };
    for (unsigned i : {1,2}) {
        connect({1,{modes.modes[i]}});
        g.externalPlugPoll();
        assert(dp.menu.live.count==1);
        expect(1000,i==1 ? 24 : 25,true);
    }
    connect(modes);
    assert(dp.online && dp.menu.live.count==5);
    g.fail=true;
    g.externalPlugPoll();
    expect(0);
    g.fail=false;
    g.externalPlugPoll();
    expect(1000,60);
    for (unsigned hz : {24,25,30,240,60}) {
        uint32_t id=0;
        for (unsigned i=0;i<dp.menu.live.count;i++)
            if (dp.menu.live.items[i].refreshHz==hz) id=dp.menu.live.items[i].id;
        assert(id && !g.set_digital_out_mode(100,id) && dp.pending && !g.fExtOnline);
        expect(0);
        sm8750dpout::stuck=true;
        dp.run();
        assert(dp.draining && !dp.online && dp.menu.changing());
        g.externalPlugPoll();
        expect(0);
        sm8750dpout::stuck=false;
        dp.run();
        assert(dp.online && !dp.draining && dp.menu.live.activeId==id);
        expect(0);
        g.externalPlugPoll();
        assert(g.fExtOnline && g.fDpAppliedTiming==id && g.fRefreshHz==hz);
        expect(id,hz);
        if (hz == 240) {
            // The producer can change before its callback. The last 240 Hz
            // layout still exists, but no live mode can be reported from it.
            omitCallback=true;
            assert(sm8750_port_publish(pan,32)==2 && !dp.pending);
            assert(g.fExtOnline && g.fPlugged && g.fDpAppliedTiming==id && g.fRefreshHz==hz);
            expect(0);
            omitCallback=false;
            assert(sm8750_port_publish(pan,32)==2);
            dp.run();
            expect(id,hz);
        }
    }
    if (failures) return 1;
    assert(!g.get_timing_attributes_gated(nullptr,true));
    assert(base.get_block_size(&client,0x41,nullptr)==kIOReturnBadArgument);
    memset(b,0xa5,sizeof b);
    for (auto len : {0ul,43ul,45ul,~0ul})
        assert(base.get_block(&client,0x41,0,nullptr,0,b,len)==kIOReturnBadArgument);
    assert(base.get_block(&client,0x41,0,nullptr,0,nullptr,44)==kIOReturnBadArgument);
    assert(base.get_block(&client,0x41,1,nullptr,0,b,44)==kIOReturnBadArgument);
    for (auto byte : b) assert(byte==0xa5);
    assert(g.set_digital_out_mode(99,1000)==kIOReturnBadArgument);
    assert(g.set_digital_out_mode(100,999)==kIOReturnBadArgument);
    dp.retry.arm();
    expect(1000,60);
    assert(dp.retry.ticks==1 && !dp.pending);
    dp.retry.clear();
    auto next=dp.menu.live;
    dp.menu.finish(next,true); // same IDs after a new link, before the next poll
    expect(0);
    g.externalPlugPoll();
    expect(1000,60);
    dp.online=false;
    expect(0);
    dp.online=true;
    dp.menu.busy=true;
    assert(g.set_digital_out_mode(100,1001)==kIOReturnNotReady);
    expect(0);
    dp.menu.busy=false;
    expect(1000,60);
    g.fExtOnline=false;
    expect(0);
    g.fExtOnline=true;
    g.fExtDp=nullptr;
    expect(0);
    g.fExtDp=&dp;
    dp.menu.live.count=0;
    expect(0);
    dp.menu.live.count=next.count;
    // A failed request is dropped from the menu. Only the new generation can confirm fallback.
    assert(!g.set_digital_out_mode(100,1002));
    dp.bridge.fail=dp.bridge.delayFailure=true;
    dp.run();
    assert(dp.draining && dp.bridge.stopping);
    expect(0);
    dp.bridge.fail=dp.bridge.stopping=false;
    dp.run();
    assert(dp.online && !dp.menu.live.find(1002) && dp.menu.live.activeId==1000);
    expect(0);
    g.externalPlugPoll();
    expect(1000,60);
    for (auto hz : {0u,23u,241u,~0u}) {
        next.items[0].refreshHz=hz;
        dp.menu.finish(next,true);
        g.externalPlugPoll();
        expect(0);
    }
    next.items[0]=kTimings[0];
    dp.menu.finish(next,true);
    g.externalPlugPoll();
    expect(1000,60);
    y700_port_status(2,0);
    expect(1000,60);
    omitCallback=true;
    assert(sm8750_port_publish(pan,32)==2 && !dp.pending);
    expect(0); // producer advanced before the callback, ports and IDs still match
    omitCallback=false;
    assert(sm8750_port_publish(pan,32)==2);
    dp.run();
    expect(1000,60);
    assert(dp.setPowerState(sm8750power::kOff,nullptr)>0);
    expect(0);
    dp.run();
    dp.setPowerState(sm8750power::kOn,nullptr);
    dp.run();
    expect(0);
    g.externalPlugPoll();
    expect(1000,60);
    pan[20]=4;
    duringFsa=pan;
    fsaCall=1;
    expect(0);
    assert(!duringFsa && dp.pending);
    g.externalPlugPoll();
    assert(!g.fExtOnline && !g.fPlugged);
    expect(0);
    pan[20]=0x44;
    assert(sm8750_port_publish(pan,32)==2);
    dp.run();
    g.externalPlugPoll();
    expect(1000,60);
    y700_port_status(1,0);
    y700_port_status(1,1u<<19);
    assert(!y700_dp_current() && dp.online);
    expect(0);
    if (!failures) puts("PASS DP applied 0x41, 4K24/25/30, 60, QHD240, HPD generation, sleep and lease");
    return failures!=0;
}
