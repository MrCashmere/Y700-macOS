// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Replay the real FC shim's TX, completion parsing, scheduling and close paths.
// No socket, UART, radio addresses, or real device input.
#include "ErhaiBtHciShim.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
using B=std::vector<uint8_t>; using Shim=sm8750bt::ErhaiBtHciShim;
static unsigned cases, checks, errors;
static void expect(bool yes) {++checks; errors+=!yes;}
static B cmd(unsigned op,bool on) {
  B b{1,uint8_t(op),0x20,uint8_t(op==0x42?6:2),uint8_t(on),0};
  b.resize(4+b[3]); return b;
}
struct In {
  B b; size_t pos=0;
  int pull(Shim &s) {
    return s.pullFrame([this](uint8_t* dst,uint32_t lim){
      size_t n=std::min<size_t>(lim,b.size()-pos);
      if(n) std::memcpy(dst,b.data()+pos,n);
      pos+=n;return uint32_t(n);
    });
  }
};
static B event(bool cc,unsigned op,unsigned status) {
  if(cc) return {4,0x0e,4,1,uint8_t(op),0x20,uint8_t(status)};
  return {4,0x0f,4,uint8_t(status),1,uint8_t(op),0x20};
}
static void deliver(Shim &s,const B &b,unsigned split) {
  B output;
  for(size_t off=0;off<b.size();) {
    size_t request=std::min<size_t>(split,b.size()-off);
    size_t got=s.forwardRealRx(b.data()+off,request,[&](const uint8_t*p,size_t n) {
      output.insert(output.end(),p,p+n);return n;
    });
    if (got!=request) std::abort();
    off+=got;
  }
  expect(output==b);
}
int main() {
  for(unsigned op:{0x0cu,0x42u}) for(bool on:{false,true})
    for(unsigned status:{0u,0x0cu,0x12u}) for(unsigned split=1;split<=7;++split)
      for(bool cs:{false,true}) {
        ++cases; Shim s;s.resetController();s.leScanActive=!on;
        In a{cmd(op,on)}, b{cmd(op,!on)};
        expect(a.pull(s)==1); expect(s.leScanActive!=on);
        s.consumeForwarded(); expect(s.leScanActive!=on);
        expect(b.pull(s)==0); expect(b.pos==b.b.size()); expect(!s.hasTxWork(true)); expect(!s.hasTxWork());
        deliver(s,event(true,0x01,0),split); expect(s.leScanActive!=on); expect(!s.hasTxWork(true));
        if(cs && !status) {
          deliver(s,event(false,op,0),split); expect(s.leScanActive!=on); expect(!s.hasTxWork(true));
        }
        deliver(s,event(!cs||!status,op,status),split);
        expect(s.leScanActive==(status?!on:on));
        // No more host bytes: the *buffered* second command is ready after reply.
        expect(s.hasTxWork(false)); expect(b.pull(s)==1);
        expect(s.txHave==b.b.size() && std::memcmp(s.txBuf,b.b.data(),b.b.size())==0);
        s.consumeForwarded(); deliver(s,event(true,op,0),split); expect(s.leScanActive!=on);
      }
  for(unsigned op:{0x0cu,0x42u}) for(bool wasSent:{false,true}) for(unsigned split=1;split<=7;++split) {
    ++cases; Shim s;s.resetController();In a{cmd(op,true)}, b{cmd(op,false)};
    expect(a.pull(s)==1);
    if(wasSent) {s.consumeForwarded();expect(b.pull(s)==0);}
    s.resetSession();expect(!s.hasTxWork(false));expect(!s.txPending());
    deliver(s,event(true,op,0),split);expect(s.leScanActive==wasSent);expect(!s.hasTxWork(false));
  }
  for(unsigned op:{0x0cu,0x42u}) {
    ++cases;Shim s;s.resetController();In a{cmd(op,true)};expect(a.pull(s)==1);
    s.consumeForwarded(false);deliver(s,event(true,op,0),7);expect(!s.leScanActive);
    s.resetController();In b{cmd(op,true)};expect(b.pull(s)==1);s.consumeForwarded();
    s.resetController();deliver(s,event(true,op,0),7);expect(!s.leScanActive);
  }
  std::printf("FC H4 direct scan cases=%u checks=%u mismatches=%u\n",cases,checks,errors);
  return errors?1:0;
}
