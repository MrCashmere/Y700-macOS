// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Compile the exact powered-worker decision after pump() against the actual FC shim.
// Endpoint, FIFO counter and sleep are inert observations; controller setup is not run.
#include "ErhaiBtHciShim.h"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <atomic>
#include <initializer_list>
using sm8750bt::ErhaiBtHciShim;
struct Port{uint32_t rawHave=0,rawCap=64; uint64_t rxBytes=0;};
constexpr unsigned kRxFifoStatus=1,kRxWordsMask=0xff;
namespace detail { unsigned seRd(const Port&,unsigned){return 0;} }
struct Worker{
  struct {Port port{};struct {bool clocked=true;} uart;} gB;
  bool isAttached=true,hostQueued=false,fBootError=false,fPowerRequest=false,fSuspended=false,fWant=false,gAbort=false;
  unsigned qbt_transport_drain_waiters=0;
  uint64_t fTxPackets=0,fShimRxDelivered=0;
  struct {std::atomic<uint32_t> wake{0}; bool sleepIfIdle(bool idle,unsigned,bool rx){return idle&&!rx;}} fUartIrq;
  bool qbt_transport_active()const{return isAttached;}
  unsigned qbt_transport_tx_pending()const{return hostQueued;}
  ErhaiBtHciShim radio{};ErhaiBtHciShim *fShim=&radio;
  unsigned decision(){
    const uint64_t rxBefore=gB.port.rxBytes,txBefore=fTxPackets,shimBefore=fShimRxDelivered;
    const uint32_t obs=fUartIrq.wake.load();
    bool slept=false, fastYield=false, rxPending=false;
#include "worker.inc"
    return slept?1:fastYield?2:0; // idle, run now, or poll at 1 ms.
  }
};
unsigned cases=0,checks=0,errors=0;
void expect(bool b){++checks; errors+=!b;}
int main() {
  for(unsigned op:{0x0cu,0x42u}) for(bool queued:{false,true}) for(bool drain:{false,true}) {
    ++cases; Worker w;w.radio.resetController();
    uint8_t bytes[]={1,uint8_t(op),0x20,uint8_t(op==0x42?6:2),1,0,0,0,0,0};
    unsigned end=bytes[3]+4,pos=0;
    auto take=[&](uint8_t*d,uint32_t n){if(n>end-pos)n=end-pos;std::memcpy(d,bytes+pos,n);pos+=n;return n;};
    expect(w.radio.pullFrame(take)==1);w.radio.consumeForwarded();
    bytes[4]=0;pos=0;expect(w.radio.pullFrame(take)==0);
    w.hostQueued=queued;w.qbt_transport_drain_waiters=drain;
    expect(w.decision()==unsigned(!drain));
    uint8_t unrelated[]={4,0x0e,4,1,3,0x0c,0}, ack[]={4,0x0e,4,1,uint8_t(op),0x20,0};
    auto eat=[](const uint8_t*,size_t n){return n;};
    expect(w.radio.forwardRealRx(unrelated,sizeof unrelated,eat)==sizeof unrelated);
    expect(w.decision()==unsigned(!drain));
    expect(w.radio.forwardRealRx(ack,sizeof ack,eat)==sizeof ack);expect(w.decision()==2);
    expect(w.radio.pullFrame(take)==1);w.radio.consumeForwarded();
    expect(w.decision()==unsigned(!queued&&!drain));
  }
  std::printf("FC H4 actual worker cases=%u checks=%u mismatches=%u\n",cases,checks,errors);
  return errors?1:0;
}
