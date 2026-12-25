// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// One UCSI producer, one DP worker. FSA and codec operations can sleep. Never
// run them in the GLINK receive callback or while selecting the data mux.
#include "Lock.hpp"
#ifndef PORT_MODEL
#include <kern/thread_call.h>
#include <kern/clock.h>
#include <mach/mach_time.h>
#endif
extern "C" int y700_accessory_switch(unsigned,unsigned);
extern "C" int y700_accessory_poll(unsigned,unsigned);
#ifdef Y700_DOCK_SLEEP
extern "C" void y700_pan_reset(void);
#endif
#ifndef PORT_MODEL
extern "C" unsigned y700_audio_mask;
extern "C" unsigned y700_audio_epoch[2];
#else
unsigned y700_audio_mask;
unsigned y700_audio_epoch[2];
#endif
namespace {
void *mutex;
unsigned &wanted=y700_audio_mask;
unsigned epoch, leaseEpoch, audio, dirty, disconnected;
#ifdef Y700_DOCK_SLEEP
unsigned altMode;
#endif
bool dp;
unsigned load(unsigned &p){ return __atomic_load_n(&p,__ATOMIC_ACQUIRE); }
bool restore(unsigned port) {
    if(!y700_accessory_switch(port,0)){
        dirty|=1u<<port;
        return false;
    }
    dirty&=~(1u<<port);
    if(audio==port)audio=0;
    return true;
}
void reconcile(bool poll=false,bool resume=false) {
    Guard g(mutex);
    if(!g.lock)return;
    unsigned mask=load(wanted);
    if(poll && audio && (mask&(1u<<audio)) && !y700_accessory_poll(audio,resume))
        if(!restore(audio))return;
    for(unsigned p=1;p<=2;++p) {
        if((dirty&(1u<<p)) || (audio==p && !(mask&(1u<<p))))
            if(!restore(p))return;
    }
    if(audio)return;
    unsigned p=(mask&2) && !dp ? 1 : (mask&4) ? 2 : 0;
    if(p){
        if(y700_accessory_switch(p,1))audio=p;
        else restore(p);
    }
}
#ifndef PORT_MODEL
thread_call_t task,timer;
unsigned due, armed;
void queue();
void timeout(thread_call_param_t,thread_call_param_t) {
    __atomic_store_n(&armed,0u,__ATOMIC_RELEASE);
    __atomic_store_n(&due,1u,__ATOMIC_RELEASE);
    queue();
}
void work(thread_call_param_t,thread_call_param_t){
    static uint64_t previous;
    static unsigned retries;
    const uint64_t a=mach_absolute_time(), c=mach_continuous_time();
    const uint64_t slept=c>=a?c-a:0;
    uint64_t ns=0;
    if(previous && slept>previous)absolutetime_to_nanoseconds(slept-previous,&ns);
    previous=slept;
    bool resume=ns>100000000;
    bool expiry=__atomic_exchange_n(&due,0u,__ATOMIC_ACQ_REL);
    reconcile(expiry || resume,resume);
    bool restorePending=false;
    {
        Guard g(mutex);
        restorePending=g.lock && dirty;
    }
    // A busy SE5 or a slow codec drain may outlive the last unplug report.
    // Stop after five attempts, then retry only on a new connector event.
    if(!expiry || !restorePending)retries=0;
    if(load(wanted) || (restorePending && retries++<5)){
        if(!timer)timer=thread_call_allocate(timeout,nullptr);
        if(timer && !__atomic_exchange_n(&armed,1u,__ATOMIC_ACQ_REL)){
            uint64_t deadline;
            unsigned delay=retries?250u<<(retries-1):1500u;
            clock_interval_to_deadline(delay,1000000,&deadline);
            thread_call_enter_delayed(timer,deadline);
        }
    }
}
void queue() {
    thread_call_t t=__atomic_load_n(&task,__ATOMIC_ACQUIRE);
    if(!t){
        auto candidate=thread_call_allocate_with_options(work,nullptr,THREAD_CALL_PRIORITY_KERNEL,THREAD_CALL_OPTIONS_ONCE);
        if(!candidate)return;
        if(__atomic_compare_exchange_n(&task,&t,candidate,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))t=candidate;
        else thread_call_free(candidate);
    }
    thread_call_enter(t);
}
#else
void queue(){reconcile();}
#endif
}
extern "C" void y700_port_status(unsigned port,unsigned flags) {
    if(port!=1 && port!=2)return;
    bool attached=flags&(1u<<19);
    unsigned op=(flags>>16)&7;
    bool accessory=attached && (flags>>29)==6;
    bool analog=accessory && !(flags&(3u<<21)) && op!=3 && (!op || (flags&(1u<<20)));
    if(port==1){
        bool blocked=!attached || accessory;
        __atomic_store_n(&disconnected,unsigned(blocked),__ATOMIC_RELEASE);
        if(blocked)__atomic_add_fetch(&epoch,1u,__ATOMIC_RELEASE);
#ifdef Y700_DOCK_SLEEP
        // UCSI Partner Flags bit 1. This only qualifies a missing-PAN
        // subscription, never a DP lane or direction decision.
        __atomic_store_n(&altMode, unsigned(!blocked && (flags & (1u<<22))), __ATOMIC_RELEASE);
        // The sole ErhaiPower worker owns both UCSI and PAN. Forget the
        // old orientation even if a replug beats the next framebuffer poll.
        if(blocked)y700_pan_reset();
#endif
    }
    if(analog)__atomic_fetch_or(&wanted,1u<<port,__ATOMIC_RELEASE);
    else {
        // Invalidate a detection spanning unplug and replug, even if the
        // next UCSI grant arrives before the sleeping worker checks the mask.
        __atomic_fetch_and(&wanted,~(1u<<port),__ATOMIC_RELEASE);
        __atomic_add_fetch(&y700_audio_epoch[port-1],1u,__ATOMIC_RELEASE);
    }
    queue();
}
#ifdef Y700_DOCK_SLEEP
// Read-only admission hint for the DP worker. Acquisition must still
// validate the UCSI epoch under the FSA lock and use a fresh PAN report.
extern "C" int y700_dp_attached(void) {
    return !load(disconnected);
}
extern "C" int y700_dp_alt_mode(void) {
    return load(altMode) != 0;
}
#endif
extern "C" int y700_dp_acquire(unsigned orientation,unsigned lanes) {
    if(orientation>1 || (lanes!=2 && lanes!=4))return 0;
    Guard g(mutex);
    if(!g.lock || dp || load(disconnected) || (load(wanted)&2) || audio==1)return 0;
    if((dirty&2) && !restore(1))return 0;
    leaseEpoch=load(epoch);
    if(!y700_accessory_switch(1,2+orientation) || load(disconnected) || load(epoch)!=leaseEpoch || (load(wanted)&2)){
        restore(1);
        return 0;
    }
    dp=true;
    return 1;
}
extern "C" int y700_dp_current(void) {
    Guard g(mutex);
    return g.lock && dp && !load(disconnected) && !(load(wanted)&2) && leaseEpoch==load(epoch);
}
extern "C" void y700_dp_release(void) {
    {
        Guard g(mutex);
        if(!g.lock || !dp)return;
        dp=false;
        restore(1);
    }
    queue();
}
