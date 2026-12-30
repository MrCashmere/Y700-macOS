// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Model only the Apple boundary. Actual queue and callback method bodies are generated in run.py.
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>
#include "Retirement.h"
struct Failure : std::runtime_error { using std::runtime_error::runtime_error; };
struct Pending {}; // a would-block wait on an executor; never invent a callback to unblock
using Handler=std::function<void()>;
struct ErrorObject {unsigned number;};
using Error=std::shared_ptr<ErrorObject>;
struct Event {uint64_t signaledValue=0;};
unsigned currentThread=1; // one caller, one deterministic serial executor
uint64_t mach_absolute_time(){return 100;}
enum Attr {DISPATCH_QUEUE_SERIAL,QOS_CLASS_USER_INTERACTIVE};
using dispatch_queue_attr_t=int;
int dispatch_queue_attr_make_with_qos_class(Attr initial, Attr qos, int priority) {
    if(initial!=DISPATCH_QUEUE_SERIAL||qos!=QOS_CLASS_USER_INTERACTIVE||priority)throw Failure("unexpected queue attrs");
    return 1;
}
struct Serial : std::enable_shared_from_this<Serial> {
    std::deque<Handler> jobs;
    bool running=false, eager=false;
    bool pump() {
        if(running||jobs.empty()) return false;
        auto f=std::move(jobs.front());jobs.pop_front(); const auto before=currentThread;
        running=true;currentThread=2;
        try { f(); } catch(...) {running=false;currentThread=before;throw;}
        running=false;currentThread=before;return true;
    }
    void drain(){while(pump()){}}
};
bool eagerOnCreation=false; // adversarial scheduling at dispatch_async
std::shared_ptr<Serial> dispatch_queue_create(const char*,int a){
    if(a!=1)throw Failure("not serial");
    auto q=std::make_shared<Serial>(); q->eager=eagerOnCreation;return q;
}
void dispatch_async(const std::shared_ptr<Serial>&q,Handler f){
    q->jobs.push_back(std::move(f));if(q->eager)q->pump();
}
struct Drawable {
    bool done=false;
    unsigned lost=0,observed=0,order=0;
    Handler presented;
    std::shared_ptr<std::vector<unsigned>> trace;
    explicit Drawable(unsigned id,std::shared_ptr<std::vector<unsigned>> t):order(id),trace(std::move(t)){}
    void addPresentedHandler(Handler f) {
        // Harsh bridge model: an already-presented drawable refuses late registration.
        // Tests quantify the missing framework contract, rather than assuming it away.
        if(done){++lost;return;} if(presented)throw Failure("already registered"); presented=std::move(f);
    }
    void present(){if(done)throw Failure("duplicate presentation");done=true;trace->push_back(order);if(presented){++observed;presented();}}
};
using DrawablePtr=std::shared_ptr<Drawable>;
struct Recording {
    Error fault;
    unsigned finished=0;
    bool okay=true;
    std::pair<uint64_t,uint64_t> finish(bool clean){
        if(finished++)throw Failure("recording finished more than once");
        okay=clean;return {10,11};
    }
    Error failure(){return fault;}
};
struct ModelCommand {
    unsigned id;
    bool scheduled=false,completed=false,baseNonVirtual=false,hadError=false;
    unsigned thread=0,waits=0;
    uint64_t startSeen=0,endSeen=0;
    Error seen;
    std::vector<Handler> handlers;
    std::unique_ptr<Recording> _recording=std::make_unique<Recording>();
    explicit ModelCommand(unsigned i):id(i){}
    virtual ~ModelCommand()=default;
    virtual void addScheduledHandler(Handler h)=0;
    void registerBase(Handler h){handlers.push_back(std::move(h));}
    void presentBase(DrawablePtr draw) {
        auto task=[draw]{draw->present();};
        // Apple framework decides whether a base class installs its own handler
        // by virtual dispatch; probe both plausible contracts explicitly.
        if(baseNonVirtual)registerBase(task);else addScheduledHandler(task);
    }
    void presentDrawable(DrawablePtr draw){presentBase(std::move(draw));}
    void didScheduleWithStartTime(uint64_t start,uint64_t end,Error error){
        if(scheduled)throw Failure("double scheduling");
        scheduled=true;thread=currentThread;startSeen=start;endSeen=end;hadError=bool(error);seen=std::move(error);
        auto callbacks=std::move(handlers);handlers.clear();for(auto &f:callbacks)f();
    }
    void waitUntilScheduled(){++waits;if(!scheduled)throw Pending();}
    void waitCompletedBase(){if(!completed)throw Pending();}
};
// These are generated at test time from exactly pinned files. Only bridge
// sends and ObjC block syntax translated to C++.
#include "baseline.inc"
#include "upstream.inc"
#include "candidate.inc"

unsigned assertions=0;
void check(bool ok,const char *what){++assertions;if(!ok)throw Failure(what);}
struct Progress {
    uint64_t value=0;
    bool gone=false;
    uint64_t fault=0;
};
struct Timeline {
    std::shared_ptr<Progress> state;
    uint64_t completed()const{return state->value;}
    bool lost()const{return state->gone;}
    uint64_t newestFault()const{return state->fault;}
    void wait(uint64_t)const{throw Failure("unexpected GPU wait in this deterministic test");}
    void sleep(uint64_t)const{throw Failure("unexpected GPU sleep");}
    void ring()const{}
};
Error gpuIsGone(){return std::make_shared<ErrorObject>(ErrorObject{92});}
Error commandBufferError(){return std::make_shared<ErrorObject>(ErrorObject{93});}
template<class C> struct Work {
    uint64_t first=0,value=0;
    std::shared_ptr<C> work;
    Error refusal;
    void finish(const Timeline& timeline)
#include "submitted.inc"
};
struct Result {
    unsigned delayedLost=0,eagerLost=0,bridgeBypassLost=0,callbacksObserved=0,clientLockFast=0,eventFast=0,computeFast=0;
    unsigned nestedWaitBlocks=0,waitBeforeWorker=0,errorsRetired=0,ordered=0,lifetime=0,wakeBursts=0;
};
template<class Q,class C> Result exercise(bool isOld,bool eventFix) {
    Result r;
    // Same API calls repeated across old/new. Worker runs after caller
    // registered its notification. This is the controllable success case.
    {
        Q q;auto trace=std::make_shared<std::vector<unsigned>>();
        std::vector<std::weak_ptr<C>> commands;
        std::vector<std::weak_ptr<Drawable>> draws;
        std::vector<unsigned> observed;
        for(unsigned i=0;i<1000;++i){
            auto c=std::make_shared<C>(&q,i);auto d=std::make_shared<Drawable>(i,trace);
            commands.push_back(c);draws.push_back(d);
            c->presentDrawable(d);c->wasSubmittedAs(i+1,7,{});
            d->addPresentedHandler([&observed,i]{observed.push_back(i);});
            r.delayedLost+=d->lost;
            if(!isOld){
                check(!c->scheduled,"presentation escaped delayed executor");check(!d->done,"early frame");
                c.reset();d.reset();
                check(!commands.back().expired()&&!draws.back().expired(),"pending callback released last reference");
            }
        }
        if(q._handlers) q._handlers->drain();
        check(trace->size()==1000,"not all frames presented");
        for(unsigned i=0;i<1000;++i){check(trace->at(i)==i,"frame order mismatch");
            check(commands[i].expired()&&draws[i].expired(),"callback keeps local objects alive after delivery");}
        r.callbacksObserved=observed.size();
        check(r.delayedLost==(isOld?1000:0)&&r.callbacksObserved==(isOld?0:1000),"late registration deferred comparison");
        r.ordered=trace->size();r.lifetime=commands.size()+draws.size();
    }
    // A plain asynchronous dispatch may run before the caller can register a
    // presented handler. All source variants are exposed under this model.
    eagerOnCreation=true;
    {
        Q q;auto trace=std::make_shared<std::vector<unsigned>>();
        for(unsigned i=0;i<64;++i){
            auto c=std::make_shared<C>(&q,i);auto d=std::make_shared<Drawable>(i,trace);
            c->presentDrawable(d);c->wasSubmittedAs(i+1,7,{});d->addPresentedHandler([]{});
            check(d->done,"adversarial worker did not run");r.eagerLost+=d->lost;
        }
        check(r.eagerLost==64,"model must expose late-registration race");
    }
    eagerOnCreation=false;
    // Unknown runtime ABI: if base class installs a handler non-virtually,
    // interception by the subclass cannot detect this kind of present.
    {
        Q q;auto trace=std::make_shared<std::vector<unsigned>>();
        auto c=std::make_shared<C>(&q,0);c->baseNonVirtual=true;
        auto d=std::make_shared<Drawable>(0,trace);c->presentDrawable(d);c->wasSubmittedAs(1,7,{});
        d->addPresentedHandler([]{});r.bridgeBypassLost=d->lost;
        check(r.bridgeBypassLost==1,"nonvirtual boundary must remain unverified");
    }
    // Client callback wants a lock held by committer; record whether it is
    // invoked while held (rather than deliberately deadlocking a fixture).
    {
        Q q;bool locked=true;auto c=std::make_shared<C>(&q,1);
        c->addScheduledHandler([&]{r.clientLockFast+=locked;});c->wasSubmittedAs(1,7,{});
        locked=false;q._handlers->drain();
        check(!r.clientLockFast&&c->thread==2,"normal client handler must run elsewhere");
    }
    // Direct internal registration of an event should be deferred just like
    // the presentation on the same queue; plain compute keeps its fast path.
    {
        Q q;auto event=std::make_shared<Event>();auto c=std::make_shared<C>(&q,1);
        c->encodeSignalEventScheduled(event,77);c->wasSubmittedAs(1,7,{});
        r.eventFast=event->signaledValue!=0;
        check(r.eventFast==!eventFix,"scheduled event routing mismatch");
        if(q._handlers)q._handlers->drain();
        check(event->signaledValue==77,"scheduled event missing");
        auto compute=std::make_shared<C>(&q,2);compute->wasSubmittedAs(2,7,{});
        r.computeFast=compute->scheduled&&compute->thread==1;check(r.computeFast,"idle no-handler command must stay fast");
    }
    // A callback may commit another command. Its recorded asynchronous entry
    // and an ordinary wake coalesce; no recursive GPU submission. Do not make
    // the synchronous wait variant magically complete on this same executor.
    {
        Q q;auto outer=std::make_shared<C>(&q,1);auto inner=std::make_shared<C>(&q,2);
        std::vector<unsigned> order;
        inner->addScheduledHandler([&]{order.push_back(2);});
        outer->addScheduledHandler([&]{
            order.push_back(1);
            q.toSubmit.push_back([&]{inner->wasSubmittedAs(2,7,{});});
            try{q.submitCommandBuffer(inner);}catch(const Pending&){++r.nestedWaitBlocks;}
        });
        outer->wasSubmittedAs(1,7,{});q._handlers->drain();
        check(order==std::vector<unsigned>{1,2},"nested async handlers out of order");
        check(r.nestedWaitBlocks==1,"explicit same-executor waiter needs bridge proof");
    }
    {
        Q q;auto a=std::make_shared<C>(&q,1);auto b=std::make_shared<C>(&q,2);
        q.toSubmit.push_back([&]{a->wasSubmittedAs(1,7,{});
            q.toSubmit.push_back([&]{b->wasSubmittedAs(2,7,{});});q.submitCommitted();});
        q.submitCommitted();check(q.submits==2&&a->scheduled&&b->scheduled,"coalesced wake failed");
        r.wakeBursts=q.submits;
    }
    // Exercise the real Retirement queue with actual extracted finish / wait
    // methods after its scheduled executor drains. Refused value zero retires
    // behind prior accepted work and preserves the error and references.
    {
        Q q;auto gpu=std::make_shared<Progress>();Retirement<Timeline,Work<C>> retire(Timeline{gpu});
        auto good=std::make_shared<C>(&q,1);good->addScheduledHandler([]{});
        auto failed=std::make_shared<C>(&q,2);failed->addScheduledHandler([]{});
        auto after=std::make_shared<C>(&q,3);after->addScheduledHandler([]{});
        Error err=std::make_shared<ErrorObject>(ErrorObject{91});auto weakError=std::weak_ptr<ErrorObject>(err);
        good->wasSubmittedAs(1,7,{});failed->wasSubmittedAs(0,7,err);after->wasSubmittedAs(2,7,{});
        retire.push({{1,1,good,{}},{2,0,failed,err},{2,2,after,{}}});err.reset();
        retire.finishDone();check(q.completed.empty(),"refused work jumped prior GPU work");
        try{good->waitUntilCompleted();}catch(const Pending&){++r.waitBeforeWorker;}
        q._handlers->drain();
        check(!weakError.expired()&&failed->hadError&&failed->seen->number==91,"error lifetime");
        gpu->value=1;retire.wait(1);
        check(q.completed==std::vector<unsigned>{1,2}&&q.completionErrors==std::vector<unsigned>{0,91},"refused work retirement");
        check(good->_recording->finished==1&&failed->_recording->finished==1&&!failed->_recording->okay,"retirement exactly once");
        good->waitUntilCompleted();failed->waitUntilCompleted();check(q.lastWait==1,"zero submission value changed wait");
        failed.reset();check(weakError.expired(),"retired error still retained");
        gpu->value=2;retire.finishDone();retire.finishDone();
        check(q.completed==std::vector<unsigned>{1,2,3}&&after->_recording->finished==1,"draining repeats");
        r.errorsRetired=q.completed.size();
        auto invalid=std::make_shared<C>(&q,4),unrelated=std::make_shared<C>(&q,5),lost=std::make_shared<C>(&q,6);
        invalid->wasSubmittedAs(4,7,{});unrelated->wasSubmittedAs(5,7,{});lost->wasSubmittedAs(6,7,{});
        retire.push({{3,4,invalid,{}},{5,5,unrelated,{}},{6,6,lost,{}}});
        gpu->value=5;gpu->fault=4;retire.finishDone();
        check(q.completed==std::vector<unsigned>{1,2,3,4,5} &&
              q.completionErrors==std::vector<unsigned>{0,91,0,93,0},"fault interval classification");
        gpu->gone=true;retire.finishDone();
        check(q.completed==std::vector<unsigned>{1,2,3,4,5,6} && q.completionErrors.back()==92 &&
              !invalid->_recording->okay && unrelated->_recording->okay && !lost->_recording->okay,"device loss completion");
        r.errorsRetired=q.completed.size();
    }
    return r;
}
void report(const Result&r){
    std::cout<<"{\"ordinary_late_lost\":"<<r.delayedLost<<",\"eager_executor_late_lost\":"<<r.eagerLost
       <<",\"nonvirtual_bridge_lost\":"<<r.bridgeBypassLost<<",\"presented_callbacks\":"<<r.callbacksObserved
       <<",\"serial_presents\":"<<r.ordered<<",\"ownership_probe_handles\":"<<r.lifetime
       <<",\"client_callback_under_lock\":"<<r.clientLockFast<<",\"internal_event_inline\":"<<r.eventFast
       <<",\"no_handler_fast_path\":"<<r.computeFast<<",\"nested_sync_wait_block\":"<<r.nestedWaitBlocks
       <<",\"wait_before_scheduled_block\":"<<r.waitBeforeWorker<<",\"retired_including_error\":"<<r.errorsRetired
       <<",\"nested_submission_drain_passes\":"<<r.wakeBursts<<"}";
}
int main(){
    try{
        auto a=exercise<baseline::Queue,baseline::Command>(true,false);
        auto b=exercise<upstream::Queue,upstream::Command>(false,false);
        auto c=exercise<candidate::Queue,candidate::Command>(false,true);
        std::cout<<"{\"baseline\":";report(a);std::cout<<",\"upstream\":";report(b);std::cout<<",\"candidate\":";report(c);
        std::cout<<",\"assertions\":"<<assertions<<"}\n";
    }catch(const std::exception&e){std::cerr<<e.what()<<"\n";return 1;}
}
