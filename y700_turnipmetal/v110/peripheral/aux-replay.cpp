// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// No hardware I/O: include the actual FC training algorithm, supply only its Io boundary.
#include "DpLinkTrain.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

using namespace sm8750dp;
using Aux=DpAuxStatus; using P=DpTrainingPattern; using T=DpTrainStatus;
enum class F { none, caps, phy, config, coding, crWrite, crRead, eqWrite, eqRead, stop };
struct Bus {
  F fault; unsigned lanes; bool gone=false, persistent=false; Aux failure=Aux::Timeout;
  unsigned attempts=0, stops=0, disable=0, faults=0, wiring=0; P pattern=P::Disabled;
  uint32_t rates[16]{}; unsigned widths[16]{};
  Bus(F f,unsigned l,bool g,bool p,Aux a):fault(f),lanes(l),gone(g),persistent(p),failure(a) {}
  Aux at(F f) {
    if (fault==f && (!faults || persistent)) { ++faults; return failure; }
    return Aux::Ack;
  }
  bool setPhy(uint32_t rate,unsigned width,unsigned swing,unsigned pre) {
    if (attempts>=16u) std::abort();
    rates[attempts]=rate; widths[attempts++]=width;
    wiring+=swing!=0 || pre!=0 || width>lanes;
    return fault!=F::phy;
  }
  void setPattern(P p){pattern=p; disable+=p==P::Disabled;}
  void delayUs(unsigned us){wiring+=us!=100 && us!=400;}
  Aux auxRead(uint32_t a,uint8_t* d,size_t n) {
    if (a==0 && n==16) {
      std::memset(d,0,n); d[0]=0x14; d[1]=0x14; d[2]=uint8_t(0xc0|lanes); d[3]=1;
      return at(F::caps);
    }
    if (a==0x202 && n==6) {
      std::memset(d,0,n); d[0]=d[1]=0x77; d[2]=1;
      wiring+=pattern!=P::Tps1 && pattern!=P::Tps3;
      return at(pattern==P::Tps1?F::crRead:F::eqRead);
    }
    std::abort();
  }
  Aux auxWrite(uint32_t a,const uint8_t* d,size_t n) {
    if (a==0x100 && n==2) {
      wiring+=uint32_t(d[0])*27000!=rates[attempts-1] || d[1]!=(widths[attempts-1]|0x80);
      return at(F::config);
    }
    if (a==0x107 && n==2) { wiring+=d[0]!=0x10 || d[1]!=1; return at(F::coding); }
    if (a==0x102 && n==1) {
      ++stops; wiring+=d[0]!=0;
      if (gone && faults) return Aux::IoError;
      return at(F::stop);
    }
    if (a==0x102 && n==1+widths[attempts-1]) {
      const bool cr=pattern==P::Tps1;
      wiring+=(!cr && pattern!=P::Tps3) || d[0]!=(cr?0x21:0x23);
      return at(cr?F::crWrite:F::eqWrite);
    }
    std::abort();
  }
};
unsigned checks=0, mismatches=0, cases=0;
void check(bool b){++checks; mismatches+=!b;}
int main(){
  const F io[]={F::config,F::coding,F::crWrite,F::crRead,F::eqWrite,F::eqRead};
  const Aux replies[]={Aux::Nack,Aux::Defer,Aux::Timeout,Aux::ShortTransfer,Aux::IoError};
  for(unsigned lanes:{1u,2u,4u}) {
    for(auto f:io) for(Aux reply:replies) for(bool gone:{false,true}) {
      Bus bus(f,lanes,gone,false,reply);
      auto r=trainDpLink(bus,lanes); ++cases;
      check(r.status==(gone?T::AuxError:T::Trained)); check(r.auxStatus==(gone?reply:Aux::Ack));
      check(r.attempts==(gone?1u:2u)); check(bus.stops==r.attempts); check(bus.disable==bus.stops);
      check(bus.pattern==P::Disabled); check(bus.wiring==0); check(bus.faults==1);
      check(r.link.rateKhz==(gone?kDpHbr2Khz:kDpHbrKhz)); check(r.link.lanes==lanes);
    }
    for (F f:{F::none,F::caps,F::phy,F::stop}) {
      Bus bus(f,lanes,false,false,Aux::Nack); auto r=trainDpLink(bus,lanes); ++cases;
      check(r.status==(f==F::none?T::Trained:f==F::phy?T::PhyError:T::AuxError));
      check(r.attempts==unsigned(f!=F::caps)); check(bus.stops==unsigned(f==F::none || f==F::stop));
      check(bus.wiring==0); check(bus.pattern==P::Disabled); check(bus.disable==bus.stops);
    }
    // Acked cleanup is not a reason to retry the same rate indefinitely.
    Bus bus(F::config,lanes,false,true,Aux::Nack); auto r=trainDpLink(bus,lanes); ++cases;
    const unsigned widths=lanes==4?3:lanes==2?2:1;
    check(r.status==T::ClockRecoveryFailed); check(r.attempts==3*widths);
    check(bus.disable==3*widths && bus.stops==3*widths); check(bus.wiring==0);
    for(unsigned l=0;l<widths;++l) for(unsigned i=0;i<3;++i) {
      const uint32_t rate[]={kDpHbr2Khz,kDpHbrKhz,kDpRbrKhz};
      check(bus.widths[l*3+i]==(lanes>>l)); check(bus.rates[l*3+i]==rate[i]);
    }
  }
  std::printf("FC DP AUX cases=%u checks=%u mismatches=%u\n",cases,checks,mismatches);
  return mismatches?1:0;
}
