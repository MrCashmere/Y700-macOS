// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Empty IO/family endpoints; the four tested producer methods are inserted verbatim.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <type_traits>
struct OSObject {}; struct IOTimerEventSource {}; struct SwapInfoBlob {};
using IOReturn=int;
constexpr int kIOReturnSuccess=0,kIOReturnUnsupported=-1;
enum {kCurrentSwap,kSwapQueueFirst,kSwapNext,kSwapID,kSwapInfoTime,kSwapDropReasons,kSwapInfoA,kSwapInfoB,kSwapInfoRing=16};
struct IOMFBSwapIORequest {IOMFBSwapIORequest *next{}; uint32_t id{},drop{},b=27; uint64_t a=91; bool hidden{},aborted{};};
struct SwapInfo { unsigned id; uint64_t w[5];};
struct Interrupt { void interruptOccurred(void*,void*,int){} };
static uint64_t tick=500,continuous=1000;
static uint64_t mach_absolute_time(){return ++tick;}
static void absolutetime_to_nanoseconds(uint64_t n,uint64_t *o){*o=n;}
#define ERHAI_TRACE(t,k,s,us,f) do { (void)(us); } while(false)
struct NativeGopDisplay : OSObject {
    IOMFBSwapIORequest *current{},*first{};
    uint64_t field264=0,fVsyncAbs=0,fVsyncSeq=0,fVsyncPrevAbs=0,fTickRuns=0,fVBLDue=0,fVBLLate=0,fVBLLateMaxNs=0;
    bool fExternal=EXTERNAL,fHwVsyncLive=false, fPlugged=true,fDisplayOn=true, held=false;
    unsigned fSwapInfoRead=0,fSwapInfoWrite=0;
    uint64_t fPendingRelbufAbs=0;
    SwapInfo fSwapInfo[kSwapInfoRing]{},info{};
    Interrupt *fVsyncEvent=nullptr;
    int delivered=0,relbuf=0,notifications=0,edges=0,finish[96]{};
    bool stale=true; // family's last completed cursor is hidden
    uint64_t get_current_absolute_time(){return continuous;}
    void finishSwap(unsigned id){if(id>=96)std::abort();++finish[id];}
    bool dropObsoleteSwaps_gated(){return false;}
    void dropDummySwaps_gated(){}
    void dropAbortedSwaps_gated(bool){
        for(auto **p=&first;*p;){auto *n=*p;
            if(n->aborted){*p=n->next;finishSwap(n->id);} else p=&n->next;}
    }
    void dropNoOpSwaps_gated(){
        for(auto **p=&first;*p;){auto *n=*p;
            if(!n->aborted&&n->hidden==stale)*p=n->next; else p=&n->next;}
    }
    void dispatchVsyncNotify(uint64_t,uint64_t){++notifications;}
    uint64_t effectivePeriodAbs(){return 17;}
    void recordVblankEdge(uint64_t,uint64_t){++edges;}
    bool panelDark() const {return !fDisplayOn;}
    void resumeOnVbl(){}
    void swap_begin_gated(){}
    bool clean_queue_gated();
    static void vblFired(OSObject*,IOTimerEventSource*);
    static void vsyncIrqCallback(void*,uint64_t,uint64_t);
    IOReturn notify_swap_done_gated(unsigned,SwapInfoBlob*,unsigned*,unsigned);
    /*EDGE*/
    IOReturn power(bool on){ /*POWER*/ return 0; }
    void reconnect([[maybe_unused]] bool attach){ /*ATTACH*/ }
};
template<class T> T& at(NativeGopDisplay *d,int k){
    if constexpr(std::is_same_v<T,uint64_t>){if(k!=kSwapInfoTime)std::abort();return d->field264;}
    else {if(k==kCurrentSwap)return d->current;if(k==kSwapQueueFirst)return d->first;std::abort();}
}
template<class T> T& at(IOMFBSwapIORequest *s,int k){
    if(!s)std::abort();
    if constexpr(std::is_pointer_v<T>){if(k!=kSwapNext)std::abort();return s->next;}
    else if constexpr(std::is_same_v<T,uint64_t>){if(k!=kSwapInfoA)std::abort();return s->a;}
    else {if(k==kSwapID)return s->id;if(k==kSwapDropReasons)return s->drop;if(k==kSwapInfoB)return s->b;std::abort();}
}
[[maybe_unused]] static void iomfbRelbufInfoDispatch(NativeGopDisplay*d,unsigned,uint64_t,uint64_t){++d->relbuf;}
static void iomfbSwapInfoDispatch(NativeGopDisplay*d,SwapInfo*s){d->info=*s;++d->delivered;}
static bool swapInfoHeld(NativeGopDisplay*d){return d->held;}
/*METHODS*/
static int checks=0,regress=0;
#define REQUIRE(x) do{++checks;if(!(x)){std::fprintf(stderr,"fixture invariant line %d\n",__LINE__);std::abort();}}while(false)
#define EXPECT(x) do{++checks;if(!(x))++regress;}while(false)
int main(){
    NativeGopDisplay d, other;
    IOMFBSwapIORequest q[40]{};
    for(unsigned i=0;i<40;++i){
        q[i].id=i+1;q[i].hidden=i%2;q[i].aborted=i%7==0;
        if(i+1<40)q[i].next=&q[i+1];
    }
    d.first=q;d.current=q;
    REQUIRE(!d.clean_queue_gated() && d.first==q);d.current=nullptr;
    REQUIRE(d.clean_queue_gated());
    auto *seen=d.first;
    for(auto &n:q){
        bool kept=seen==&n;if(kept) seen=seen->next;
        EXPECT(kept==!n.aborted);
        EXPECT(d.finish[n.id]==int(n.aborted));
    }
    REQUIRE(!seen);
    d.first=nullptr; REQUIRE(!d.clean_queue_gated());
    d.first=&q[0];q[0].next=nullptr;q[0].aborted=true;
    REQUIRE(!d.clean_queue_gated() && d.first==nullptr);
    IOMFBSwapIORequest req;req.id=70;
    d.current=other.current=&req;
    constexpr bool abi2=NATIVE_GOP_IOMFB_ABI==2;
    if(!abi2) d.field264=other.field264=123456;
    auto report=[&](NativeGopDisplay &x,uint64_t v){
        int prev=x.delivered;
        REQUIRE(x.notify_swap_done_gated(req.id,nullptr,nullptr,0)==0 && x.delivered==prev+1);
        REQUIRE(x.info.id==70 && x.info.w[2]==req.a && x.info.w[3]==req.b);
        EXPECT(x.info.w[0]==(abi2?v:x.field264));
    };
    report(d,0);
    continuous=1013; d.vblFired(&d,nullptr);
    report(d,1013); report(other,0); // dispatch never depended on actual VSync subscribers
    REQUIRE(d.edges==1 && d.notifications==int(!EXTERNAL));
    d.fHwVsyncLive=true;continuous=2111;
    d.vblFired(&d,nullptr); report(d,EXTERNAL?2111:1013);
    continuous=3123;d.vsyncIrqCallback(&d,599,4);
    report(d,EXTERNAL?2111:3123);
    REQUIRE(d.fVsyncAbs==599 && d.fVsyncSeq==4);
    d.power(true);report(d,EXTERNAL?2111:3123); // unchanged state is not a new epoch
    d.power(false);report(d,0);
    continuous=5123;d.vsyncIrqCallback(&d,700,5); report(d,0);
    d.power(true);report(d,0); // last edge was while off
    if(EXTERNAL){
        d.fPlugged=false;continuous=6101;d.vblFired(&d,nullptr);report(d,0);
        d.reconnect(true);report(d,0);
        continuous=6223;d.vblFired(&d,nullptr);d.reconnect(false);report(d,6223);
    }
    int prev=d.delivered;d.held=true;d.notify_swap_done_gated(71,nullptr,nullptr,0);
    REQUIRE(d.delivered==prev);
    d.held=false;d.notify_swap_done_gated(72,nullptr,nullptr,0);
    REQUIRE(d.delivered==prev+2 && d.info.id==72);
    req.drop=1;d.fPendingRelbufAbs=999;prev=d.delivered;
    REQUIRE(d.notify_swap_done_gated(73,nullptr,nullptr,0)==kIOReturnUnsupported && !d.fPendingRelbufAbs && d.delivered==prev);
    REQUIRE((d.relbuf!=0)==(abi2&&!EXTERNAL));
    if(PATCHED ? regress!=0 : regress==0) return 1;
    std::printf("{\"assertions\":%d,\"mismatches\":%d}\n",checks,regress);
}
