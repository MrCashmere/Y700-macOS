// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Extracted FC NativeUfs completion scheduler. All OS calls are boundary mocks:
// no storage, interrupt line, kernel thread, address-space or hardware operation.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>
using thread_call_t=unsigned *; using thread_t=unsigned *;
using event_t=char *; using wait_result_t=int;
using thread_continue_t=void (*)(void *,wait_result_t);
constexpr int FALSE=0, TRUE=1, THREAD_AWAKENED=1, THREAD_UNINT=2, KERN_SUCCESS=0;
constexpr thread_continue_t THREAD_CONTINUE_NULL=nullptr;
static unsigned checks=0,cases=0,errors=0;
void expect(bool x){++checks;errors+=!x;}
#include "native-state.inc"
static unsigned threadIds[]={1,2,3,4},callIds[]={11,12,13,14};
static unsigned started, attempts, deallocated, startsAllowed, waitCalls, blockCalls;
static std::vector<unsigned> deferred;
static std::vector<int> wakes;
void thread_call_enter(thread_call_t call){deferred.push_back(*call);}
#ifdef TM110
void thread_wakeup_prim(event_t e,int one,int reason){expect(e==&gDeliveryEvent && reason==THREAD_AWAKENED);wakes.push_back(one);}
void assert_wait(event_t e,int mode){expect(e==&gDeliveryEvent && mode==THREAD_UNINT);++waitCalls;}
void thread_block(thread_continue_t resume){expect(resume==nullptr);++blockCalls;}
struct EngineNeverRunsInThisBoundaryTest {
  void drainCompletions(){std::abort();}
  void waitForCompletions(){std::abort();}
} gAsyncEngine;
static thread_continue_t entry;
int kernel_thread_start(thread_continue_t callback,void *arg,thread_t *out) {
  ++attempts;expect(arg==nullptr && callback!=nullptr);entry=callback;
  if(started>=startsAllowed){*out=nullptr;return 1;}
  *out=&threadIds[started++];return KERN_SUCCESS;
}
void thread_deallocate(thread_t t){expect(t!=nullptr && *t==deallocated+1);++deallocated;}
#endif
struct Port{
#include "native-port.inc"
};
#ifdef TM110
#include "native-start.inc"
#endif
int main(){
  for(unsigned available=0;available<=4;++available){
    startsAllowed=available; started=attempts=deallocated=waitCalls=blockCalls=0;
    for(unsigned i=0;i<4;++i)gDeliveryCalls[i]=&callIds[i];
    gDeliveryNext=0;
    Port p;
#ifdef TM110
    gDeliveryThreads=0; hostStartDelivery();
    expect(gDeliveryThreads==available && started==available && deallocated==available);
    expect(attempts==available+unsigned(available<4)); expect(entry==hostDeliveryThread);
    if(available){p.prepareDeliveryWait();p.deliveryWait();expect(waitCalls==1 && blockCalls==1);}
#else
    (void)wakes;(void)threadIds;
#endif
    uint32_t expectedIndex=0;
    for(unsigned count=0;count<=9;++count){
      ++cases; deferred.clear();wakes.clear();p.scheduleDelivery(count);
#ifdef TM110
      if(available){
        expect(deferred.empty());
        if(count>=available){expect(wakes.size()==1 && wakes[0]==FALSE);}
        else {expect(wakes.size()==count);for(int one:wakes)expect(one==TRUE);}
        continue;
      }
#endif
      const unsigned n=count<4?count:4;
      expect(wakes.empty() && deferred.size()==n);
      for(unsigned i=0;i<n;++i)expect(deferred[i]==callIds[(expectedIndex+i)%4]);
      expectedIndex+=n;expect(gDeliveryNext==expectedIndex);
    }
  }
  std::printf("FC UFS native scheduling cases=%u checks=%u mismatches=%u\n",cases,checks,errors);
  return errors?1:0;
}
