// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Ordinary host-simulated H4 request/reply streams. No device, real addresses or radio.
#include "ErhaiBtHciShim.h"
#include "H4TxPolicy.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
using Bytes=std::vector<uint8_t>;
using Shim=sm8750bt::ErhaiBtHciShim;
static unsigned checks=0,errors=0,cases=0;
static std::string label;
static void verify(bool b,int line){++checks;if(!b){++errors;std::fprintf(stderr,"%s line %d mismatch\n",label.c_str(),line);}}
#define V(b) verify((b),__LINE__)
static void named(std::string s){label=std::move(s);++cases;}
struct In {
  Bytes bytes; size_t cursor=0;
  int pull(Shim &s){return s.pullFrame([&](uint8_t *p,uint32_t n){
    const auto k=std::min<std::size_t>(n,bytes.size()-cursor); if(k)std::memcpy(p,bytes.data()+cursor,k);
    cursor+=k;return uint32_t(k);
  });}
};
static Bytes cmd(uint16_t op,const Bytes &params={}) {
  Bytes b{1,uint8_t(op),uint8_t(op>>8),uint8_t(params.size())};b.insert(b.end(),params.begin(),params.end());return b;
}
static Bytes addressCmd(){return cmd(0x2005,{0x11,2,3,4,5,0xc0});}
static Bytes cc(uint16_t op,uint8_t status) {return {4,0x0e,4,1,uint8_t(op),uint8_t(op>>8),status};}
static Bytes cs(uint16_t op,uint8_t status) {return {4,0x0f,4,status,1,uint8_t(op),uint8_t(op>>8)};}
// check own-address policy over several distinct real HCI syntax paths (not an artificial member read).
static void available(Shim &s,bool desired){
  struct Cmd {uint16_t op;uint8_t len,at;};
  for(const Cmd c: {Cmd{0x2006,15,5},Cmd{0x200b,7,5},Cmd{0x200d,25,12},Cmd{0x2041,3,0},Cmd{0x2043,10,1}}) {
    for(uint8_t type:{uint8_t(1),uint8_t(3)}){
      uint8_t b[27]{};b[c.at]=type;s.sanitizeStandardCmd(c.op,b,c.len);V(b[c.at]==(desired?type:uint8_t(type&~1)));
    }
  }
}
static void send(Shim &s,Bytes b){In in{std::move(b)};V(in.pull(s)==1);V(in.cursor==in.bytes.size());uint64_t sends=0;
 V(y700::bt::finishFrame(s,sends,sm8750bt::kBtOk)==y700::bt::FrameResult::Complete);V(sends==1&&!s.txReady);}
static void reply(Shim &s,const Bytes &bytes,size_t step=7, bool same=true){
  Bytes observed;size_t pos=0,tries=0;
  while(pos<bytes.size()){
    size_t n=std::min(step,bytes.size()-pos);
    auto k=s.forwardRealRx(bytes.data()+pos,n,[&](const uint8_t*p,size_t q){observed.insert(observed.end(),p,p+q);return q;});
    if(k==0 || k>n || ++tries>16u){V(false);return;}pos+=k;
  }
  if(same)V(observed==bytes);
}
static void ordinary(){
  const Bytes ok=cc(0x2005,0), reject=cc(0x2005,0x0c), err=cs(0x2005,0x0c), progress=cs(0x2005,0);
  // Four independent reply contracts, at every packet-fragment size, with/without previously accepted rotation.
  for(bool confirmed:{false,true})for(unsigned k=0;k<4;k++)for(unsigned step=1;step<=7;step++){
    named("reply/"+std::to_string(confirmed)+"/"+std::to_string(k)+"/"+std::to_string(step));Shim s;s.resetController();
    if(confirmed){send(s,addressCmd());reply(s,ok,step);}
    available(s,confirmed);send(s,addressCmd());available(s,true);
    if(k==0){reply(s,ok,step);available(s,true);}
    if(k==1){reply(s,reject,step);available(s,confirmed);}
    if(k==2){reply(s,err,step);available(s,confirmed);}
    if(k==3){reply(s,progress,step);available(s,true);reply(s,reject,step);available(s,confirmed);}
    V(s.rxFramer.pos==0);V(!s.txPending());
  }
  // Two in-flight commands. Their two answers are separately retired; rejection never removes the last successful rotation.
  for(unsigned a=0;a<3;a++)for(unsigned b=0;b<3;b++)for(unsigned step:{1u,3u,7u}){
    const Bytes events[]{ok,reject,err};named("two-pending/"+std::to_string(a)+"/"+std::to_string(b)+"/"+std::to_string(step));
    Shim s;send(s,addressCmd());send(s,addressCmd());reply(s,events[a],step);available(s,true);
    s.resetSession();reply(s,events[b],step);available(s,a==0||b==0);V(!s.txPending());
  }
  // A physical transmit accepted by the mock UART changes pending state, a park or cancellation does not.
  for(bool previous:{false,true})for(unsigned action=0;action<3;action++)for(bool rst:{false,true}){
    named("park-reset/"+std::to_string(previous)+"/"+std::to_string(action)+"/"+std::to_string(rst));Shim s;
    if(previous){send(s,addressCmd());reply(s,ok);}
    In in{rst?cmd(0x0c03):addressCmd()};V(in.pull(s)==1);available(s,previous);uint64_t sent=0;
    V(y700::bt::finishFrame(s,sent,sm8750bt::kBtCancelled)==y700::bt::FrameResult::Park);V(sent==0&&s.txReady);
    if(action==0){s.resetSession();available(s,previous);V(!s.txReady);}
    if(action==1){s.consumeForwarded(false);available(s,previous);V(!s.txReady);}
    if(action==2){
      V(in.pull(s)==1);V(y700::bt::finishFrame(s,sent,sm8750bt::kBtOk)==y700::bt::FrameResult::Complete);
      V(sent==1);available(s,!rst);
      if(rst){reply(s,ok);available(s,false);} // an old completion cannot authorise an address with no pending command.
      else{reply(s,reject);available(s,previous);}
    }
  }
  // Host TTY closes between valid fragments of a controller answer, without powering down the controller.
  for(bool statusError:{false,true})for(bool prior:{false,true})for(unsigned prefix=1;prefix<=6;prefix++){
    named("close-rx/"+std::to_string(statusError)+"/"+std::to_string(prior)+"/"+std::to_string(prefix));Shim s;
    if(prior){send(s,addressCmd());reply(s,ok);}
    send(s,addressCmd());Bytes answer=statusError?err:ok;
    reply(s,Bytes(answer.begin(),answer.begin()+prefix),prefix);s.resetSession();V(s.rxFramer.pos==prefix);
    reply(s,Bytes(answer.begin()+prefix,answer.end()));available(s,!statusError||prior);V(s.rxFramer.pos==0);
  }
  for(unsigned steps:{1u,2u,7u})for(bool prior:{false,true}){
    named("other-completion/"+std::to_string(steps)+"/"+std::to_string(prior));Shim s;
    if(prior){send(s,addressCmd());reply(s,ok);}
    send(s,addressCmd());reply(s,cc(0x2006,0),steps);reply(s,cs(0x2042,0x0c),steps);available(s,true);
    reply(s,reject,steps);available(s,prior);
    s.resetController();reply(s,ok,steps);available(s,false);
  }
}
static void held(){
  // Unrelated, valid event in a live scan or advertising transaction. Explicitly exercise both
  // real held flush buffers using a receiver with a small budget, then close the old client.
  for(bool scan:{false,true})for(bool prior:{false,true})for(unsigned k=0;k<3;k++)for(unsigned cut=0;cut<=6;cut++){
    named("held/"+std::to_string(scan)+"/"+std::to_string(prior)+"/"+std::to_string(k)+"/"+std::to_string(cut));
    Shim s;if(prior){send(s,addressCmd());reply(s,cc(0x2005,0));}
    send(s,addressCmd());available(s,true); // two independent commands may coexist while a reply is in flight.
    if(scan){send(s,cmd(0xfe29,{0x43,2,1,0,1,0,0,0,0}));V(s.scanTrans!=Shim::ScanTrans::Idle);}
    else {Bytes p(25);p[0]=0;p[10]=1;send(s,cmd(0x2036,p));V(s.advRandTrans!=Shim::AdvRandTrans::Idle);}
    const Bytes answer=k==0?cs(0x2005,0x0c):k==1?cc(0x2005,0x0c):cc(0x2005,0);
    size_t budget=cut;
    const size_t accepted=s.forwardRealRx(answer.data(),answer.size(),[&](const uint8_t*,size_t n){
      auto q=std::min(n,budget);budget-=q;return q;});
    V(accepted<=7 && accepted>=6);
    const auto remaining=scan?s.scanFlushLen-s.scanFlushPos:s.advRandFlushLen-s.advRandFlushPos;
    if(k==0)V(remaining==7-cut);
    if(cut<6)V(remaining>0);
    s.resetSession();V(!s.txPending()&&!s.rxAvailable());
    if(accepted<answer.size())reply(s,Bytes(answer.begin()+accepted,answer.end()));
    available(s,prior||k==2);V(s.rxFramer.pos==0);
    if(scan){
      const Bytes scanOk=cc(0x2042,0);reply(s,scanOk,3,false);
      V(s.leScanActive);V(!s.txPending()&&!s.rxAvailable()); // don't synthesize a reply to the next TTY.
    }else{reply(s,cc(0x2036,0));V(!s.txPending()&&!s.rxAvailable());}
  }
}
static void ordinaryScanCredit(){
  // An address answer must not settle an unrelated actual standard scan command.
  for(unsigned op:{0x200cu,0x2042u})for(bool en:{false,true})for(unsigned step:{1u,7u}){
    named("direct-scan/"+std::to_string(op)+"/"+std::to_string(en)+"/"+std::to_string(step));Shim s;
    send(s,addressCmd());Bytes p(op==0x2042?6:2);p[0]=en;s.leScanActive=!en;send(s,cmd(uint16_t(op),p));
    reply(s,cc(0x2005,0x0c),step);available(s,false);V(s.leScanActive!=en);
    V(s.pendingScanOpcode==op);reply(s,cc(uint16_t(op),0),step);V(s.leScanActive==en);V(!s.pendingScanOpcode);
  }
}
int main(){ordinary();held();ordinaryScanCredit();std::printf("FC H4 random address replay cases=%u checks=%u differences=%u\n",cases,checks,errors);return errors?1:0;}
