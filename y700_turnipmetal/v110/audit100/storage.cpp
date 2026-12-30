// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// All port calls use an in-memory boundary. No device, MMIO, kernel or GPU execution.
#include <algorithm>
#include <array>
#include <atomic>
#include <barrier>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>
#include "UfsAsyncQueue.h"
#include "UfsCpuQos.h"
#include "MemorylessPool.h"
#include "PipelineVariants.h"
#include "Retirement.h"

static unsigned checks, failures;
#define CHECK(p) do { ++checks; if(!(p)) { ++failures; if(failures<=8) std::fprintf(stderr,"behavior mismatch %d\n",__LINE__); } }while(0)
struct Record { unsigned calls=0; int status=99; unsigned ocs=99; bool live=false; };
static void cb(void* ctx,int status,uint32_t ocs,bool live){
    auto &r=*static_cast<Record*>(ctx); ++r.calls;r.status=status;r.ocs=ocs;r.live=live;
}
struct Queue {
    uint32_t db=0, is=0, ie=0;std::vector<unsigned> submitted;
    void submit(uint32_t i){submitted.push_back(i);db|=1u<<i;}
    uint32_t readInterruptStatus(){return is;}
    void ackTransferCompletion(){is&=~kUfsIrqUtrcs;}
    void enableInterrupts(uint32_t mask){ie=mask;}
    void maskInterrupts(){ie=0;}
    uint32_t completedMask(uint32_t outstanding){return outstanding & ~db;}
    void complete(unsigned i){db&=~(1u<<i);is|=kUfsIrqUtrcs;}
};
struct Port {
    unsigned nSchedules=0,wakeCount=0,delivery=0;
    uint64_t clock=100,timer=0;bool irqLocked=false,timerLocked=false;
    std::array<uint32_t,32> ocs{};std::array<unsigned,32> prep{};std::array<Record,32> direct{};
    std::function<void(unsigned)> onPrepare;
    uint64_t now(){return clock;}
    void lockIrq(){CHECK(!irqLocked);irqLocked=true;} void unlockIrq(){CHECK(irqLocked);irqLocked=false;}
    void lockTimeout(){CHECK(!timerLocked);timerLocked=true;} void unlockTimeout(){CHECK(timerLocked);timerLocked=false;}
    uint32_t readOcs(unsigned i){CHECK(irqLocked);return ocs[i];}
    void wakeDirect(unsigned i,int s,uint32_t o,bool l){CHECK(!irqLocked);++wakeCount;cb(&direct[i],s,o,l);}
    void scheduleDelivery(unsigned n){CHECK(!irqLocked);delivery+=n;}
    void prepareDeliveryWait(){CHECK(irqLocked);} void deliveryWait(){CHECK(!irqLocked);}
    void armTimeout(uint64_t n){CHECK(timerLocked&&!irqLocked);timer=n;}
    void cancelTimeout(){CHECK(timerLocked&&!irqLocked);timer=0;}
    void scheduleRecovery(){CHECK(!irqLocked);++nSchedules;}
    void prepareRequeue(unsigned i){CHECK(!irqLocked);++prep[i];if(onPrepare)onPrepare(i);}
};
using Engine=UfsAsyncEngine<Queue,Port>;
static void r71(){ // FC cached-list-compatible 2*s and arbitrary legal completion ordering.
    for(unsigned depth:{2u,4u,8u,16u}){
        Queue q;Port p;Engine e(q,p);e.reset(depth);std::array<Record,16> events{};
        for(unsigned s=0;s<depth;++s){p.ocs[s]=(s%3)?0:7;CHECK(e.submit(s,s*2,10000,cb,&events[s]));}
        for(unsigned k=0;k<depth;++k){
            unsigned s=(k*3+1)%depth;q.complete(s*2);++p.clock;
            CHECK(e.handleInterrupt()==1);CHECK(e.drainCompletions()==1);
            CHECK(events[s].calls==1&&events[s].ocs==p.ocs[s]&&events[s].status==(p.ocs[s]?kUfsAsyncIoError:kUfsAsyncOk));
        }
        CHECK(e.outstandingMask()==0);CHECK(e.completions==depth);
    }
}
static void r72(){ // A producer reaches a different slot during recovery's unlocked preparation.
    for(unsigned entryShift:{0u,1u}){
        Queue q;Port p;Engine e(q,p);std::array<Record,4> a{};
        CHECK(e.submit(0,entryShift,200,cb,&a[0])); CHECK(e.submit(1,entryShift+2,300,cb,&a[1]));
        p.clock=210;CHECK(e.checkTimeouts(p.clock)==0);CHECK(e.isRecovering());
        p.onPrepare=[&](unsigned s){if(s==0){
            p.clock+=5; CHECK(e.submit(2,entryShift+4,p.clock+250,cb,&a[2]));
            CHECK(e.outstandingMask()==0 && e.isRecovering() && q.submitted.size()==2);
        }};
        q.db=0;q.is=0;CHECK(e.finishRecovery(true,true)==3);
        CHECK(p.prep[0]==1&&p.prep[1]==1&&p.prep[2]==0);
        CHECK(e.heldSubmits==1&&e.requeued==2&&e.recovered==1);
        q.db=0;q.is=kUfsIrqUtrcs;CHECK(e.handleInterrupt()==3);CHECK(e.drainCompletions()==3);
        for(unsigned s=0;s<3;++s)CHECK(a[s].calls==1&&a[s].status==0);
    }
}
static void r73(){ // A held new request cannot be marked live; failed reset partitions old from new.
    for(bool stopped:{false,true})for(bool timeout:{false,true}){
        Queue q;Port p;Engine e(q,p);std::array<Record,4>a{};
        CHECK(e.submit(0,0,200,cb,&a[0]));CHECK(e.submitDirect(1,1,230));
        p.clock=240;if(timeout) e.checkTimeouts(p.clock);else CHECK(e.startRecovery());
        CHECK(e.submit(2,2,500,cb,&a[2]));CHECK(e.submitDirect(3,3,700));
        CHECK(e.finishRecovery(false,stopped)==0&&e.isDown()&&!e.isRecovering());
        int reason=timeout?kUfsAsyncTimeout:kUfsAsyncFatal;
        CHECK(a[0].calls==1&&a[0].status==reason&&a[0].ocs==15&&a[0].live==!stopped);
        CHECK(p.direct[1].calls==1&&p.direct[1].status==reason&&p.direct[1].live==!stopped);
        CHECK(a[2].calls==1&&a[2].status==kUfsAsyncFatal&&!a[2].live);
        CHECK(p.direct[3].calls==1&&p.direct[3].status==kUfsAsyncFatal&&!p.direct[3].live);
        CHECK(e.drainCompletions()==0&&e.outstandingMask()==0);
        CHECK(!e.submit(0,0,900,cb,&a[0]));
    }
}
static void r74(){ // Boundary: direct wakes and callbacks have correct disjoint latency accounting.
    for(unsigned firstDelay:{0u,1u,100u})for(unsigned secondDelay:{0u,1u,750u}){
        Queue q;Port p;Engine e(q,p);Record r{};p.clock=1000;
        CHECK(e.submitDirect(1,1,3000));p.clock=1100;CHECK(e.submit(0,0,3000,cb,&r));
        p.clock=1100+firstDelay;q.complete(0);q.complete(1);
        CHECK(e.handleInterrupt()==2);CHECK(p.wakeCount==1&&p.direct[1].calls==1&&r.calls==0);
        CHECK(e.devTicks==100+2*firstDelay);
        p.clock+=secondDelay;CHECK(e.drainCompletions()==1&&r.calls==1);
        CHECK(e.irq2cbTicks==secondDelay&&e.irq2cbCount==unsigned(secondDelay>0));
        CHECK(e.drainCompletions()==0&&e.irq2cbTicks==secondDelay);
    }
}
struct QosPort {
    uint64_t clock=1000,lastDelay=0;unsigned attempts=0,releases=0,arms=0,cancels=0;
    int handle=-1;bool locked=false,available=false,active=true;
    uint64_t now(){return clock;} uint64_t ticks(uint32_t us){return uint64_t(us)*2;}
    bool wanted(){return active;}
    int hold(uint32_t n){CHECK(locked&&handle<0&&n>0);++attempts;if(!available)return -1;return handle=42;}
    void release(int h){CHECK(locked && h==handle);handle=-1;++releases;}
    void lock(){CHECK(!locked);locked=true;} void unlock(){CHECK(locked);locked=false;}
    void arm(uint64_t t){CHECK(!locked);++arms;lastDelay=t;}
    void cancel(){CHECK(!locked);++cancels;lastDelay=0;}
};
static void r75(){ // Rejected latency hold doesn't count as a successful lease, next arrival can recover.
    for(unsigned denied=1;denied<=8;++denied){
        UfsCpuQos q;QosPort p;
        for(unsigned i=0;i<denied;++i){ufsCpuQosBegin(p,q);CHECK(q.handle<0&&q.holds==0&&q.inflight==i+1);}
        CHECK(p.attempts==denied);
        p.available=true;ufsCpuQosBegin(p,q);CHECK(p.attempts==denied+1&&q.holds==1&&p.handle==42);
        for(unsigned i=0;i<denied;++i){ufsCpuQosEnd(p,q);CHECK(p.arms==0);}
        ufsCpuQosEnd(p,q);CHECK(p.arms==1&&p.lastDelay==20000);
        p.clock+=20000;ufsCpuQosTimer(p,q);
        CHECK(q.handle<0&&q.releases==1&&q.heldTicks==20000&&p.releases==1);
    }
}
static void r76(){ // Resume while virtual work remains outstanding, then stale timer and repeated quiesce.
    for(unsigned inflight=1;inflight<=8;++inflight){
        UfsCpuQos q;QosPort p;p.available=true;
        ufsCpuQosBegin(p,q);ufsCpuQosEnd(p,q);CHECK(q.armed);
        ufsCpuQosQuiesce(p,q);ufsCpuQosQuiesce(p,q);CHECK(q.releases==1&&p.cancels==2&&!q.armed&&q.handle<0);
        for(unsigned i=0;i<inflight;++i)ufsCpuQosBegin(p,q);
        CHECK(q.inflight==inflight&&q.handle<0&&p.attempts==1);
        p.clock+=30000;ufsCpuQosTimer(p,q);CHECK(p.releases==1&&p.handle<0);
        ufsCpuQosResume(p,q);CHECK(p.handle==42&&p.attempts==2&&q.holds==2);
        ufsCpuQosResume(p,q);CHECK(p.attempts==2);
        for(unsigned i=0;i<inflight;++i)ufsCpuQosEnd(p,q);
        CHECK(q.armed&&q.inflight==0);
        p.clock+=20000;ufsCpuQosTimer(p,q);CHECK(p.releases==2&&q.handle<0&&q.releases==q.holds);
    }
}
using Clock=std::chrono::steady_clock;
using Pool=MemorylessPool<std::shared_ptr<unsigned>,Clock>;
static Clock::time_point at(unsigned ms){return Clock::time_point{std::chrono::milliseconds(ms)};}
static void r77(){ // Clock sampled before mutex; two callers can publish times in reverse order.
    for(unsigned delta:{1u,10u,100u,1000u}){
        Pool p(4,std::chrono::seconds(15));
        p.give(std::make_shared<unsigned>(1),1024,at(2000));
        p.give(std::make_shared<unsigned>(2),1024,at(1000));
        const auto delay=p.trim(at(2000+delta));
        // Independent absolute expiry of oldest remaining timestamp is 16000.
        CHECK(delay&&*delay==std::chrono::milliseconds(14000-delta));
        CHECK(p.size()==2);
        const auto next=p.trim(at(16000));CHECK(next&&*next==std::chrono::milliseconds(1000)&&p.size()==1);
        CHECK(p.take(1024)&&!p.take(1024));
    }
}
static void r78(){ // No-memory (nullopt) is retried; compile refusal (engaged nullptr) is final.
    for(unsigned failuresBefore=1;failuresBefore<=8;++failuresBefore){
        PipelineVariants<int*> variants;int good=7,other=8;unsigned attempts=0;
        auto make=[&]()->std::optional<int*>{++attempts;if(attempts<=failuresBefore)return {};return &good;};
        for(unsigned i=0;i<failuresBefore;++i)CHECK(!variants.find(42,make));
        CHECK(variants.find(42,make)==std::optional<int*>{&good});
        CHECK(variants.find(42,[]{return std::optional<int*>{nullptr};})==std::optional<int*>{&good});
        CHECK(attempts==failuresBefore+1);
        unsigned rejected=0;CHECK(variants.find(43,[&]()->std::optional<int*>{++rejected;return nullptr;})==std::optional<int*>{nullptr});
        CHECK(variants.find(43,[&]()->std::optional<int*>{++rejected;return &other;})==std::optional<int*>{nullptr});
        CHECK(rejected==1);
    }
}
static void r79(){ // Competing compiler callbacks for same key must agree on a single canonical winner.
    for(unsigned batch=0;batch<12;++batch){
        PipelineVariants<int*> v;std::array<int,4> slots{1,2,3,4};
        std::array<std::optional<int*>,4> out;std::array<std::thread,4> threads;std::barrier all(4);
        std::atomic<unsigned> calls{0};
        for(unsigned i=0;i<4;++i)threads[i]=std::thread([&,i]{
            out[i]=v.find(batch,[&]()->std::optional<int*>{++calls;all.arrive_and_wait();return &slots[i];});
        });
        for(auto &t:threads)t.join();
        CHECK(calls==4&&out[0].has_value()&&*out[0]);
        for(unsigned i=1;i<4;++i)CHECK(out[i]==out[0]);
        CHECK(v.find(batch,[]{return std::optional<int*>{nullptr};})==out[0]);
    }
}
struct Timeline{
    uint64_t *value;bool *gone;
    uint64_t completed()const{return *value;}bool lost()const{return *gone;}
    void wait(uint64_t)const{std::abort();} // Fixture advances timeline before wait; a wait on GPU is not allowed.
    void sleep(uint64_t)const{std::abort();}void ring()const{}
};
struct Work {uint64_t value=0;unsigned resource=0,name=0;std::vector<unsigned>*done=nullptr;
    void finish(const Timeline&){done->push_back(name);}
};
static void r80(){ // "newest" excludes retired work, even among zero-value entries that inherit predecessor value.
    for(unsigned mask=0;mask<16;++mask){
        uint64_t reached=0;bool gone=false;std::vector<unsigned> done;Retirement<Timeline,Work> r(Timeline{&reached,&gone});
        std::vector<Work> batch;std::vector<std::pair<uint64_t,unsigned>> ref;
        uint64_t serial=0;
        for(unsigned i=0;i<8;++i){
            unsigned res=(i+mask)%3;
            bool reject=i%2==1&&(mask&(1u<<(i/2)));
            if(!reject)++serial;
            batch.push_back({reject?0u:serial,res,i,&done});ref.push_back({serial,res});
        }
        r.push(batch);
        for(reached=0;reached<=serial;++reached){
            r.finishDone();
            auto expected=static_cast<unsigned>(std::count_if(ref.begin(),ref.end(),[&](auto item){return item.first<=reached;}));
            CHECK(done.size()==expected);
            for(unsigned i=0;i<done.size();++i)CHECK(done[i]==i);
            for(unsigned resource=0;resource<3;++resource){
                uint64_t newest=0;for(auto item:ref)if(item.second==resource&&item.first>reached)newest=item.first;
                CHECK(r.newest([&](const Work&w){return w.resource==resource;})==newest);
            }
        }
    }
}
int main(int argc,char**argv){
    if(argc!=2)return 3;
    int r=std::atoi(argv[1]);
    void(*f[])()={r71,r72,r73,r74,r75,r76,r77,r78,r79,r80};
    if(r<71||r>80)return 3;
    f[r-71]();std::printf("{\"checks\":%u,\"mismatches\":%u}\n",checks,failures);return failures?2:0;
}
