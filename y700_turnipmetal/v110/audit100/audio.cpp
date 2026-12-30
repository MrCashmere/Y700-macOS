// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// A separate behavioral oracle for normal audio userspace/driver state, no real audio or DSP access.
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <deque>
#include <vector>
#include "AudioTiming.h"
#include "AudioControl.h"
#include "AudioRecovery.h"
#include "OutputVolume.h"
#include "AudioSequence.h"
#include "Sm8750Gpr.h"
static unsigned checks,bad,round_no;
#define C(x) do {++checks;if(!(x)){if(bad<4)std::fprintf(stderr,"R%u line %u: %s\n",round_no,__LINE__,#x);++bad;}}while(0)
static void R11(){
 // Fill only the selected cyclic span, including interleaved channel order.
 for(unsigned nh:{1,2,3,5,8,127,7680})for(unsigned ch:{1,2,4})
 for(unsigned pos:{0u,nh-1,nh/2,nh+1})for(unsigned n:{0u,1u,nh/2,nh,nh+3}){
  std::vector<int16_t> ring(nh*ch+4,1122),want=ring,src(n*ch);
  for(unsigned i=0;i<src.size();++i)src[i]=int16_t(i%23137-11000);
  for(unsigned f=0;f<n;++f)for(unsigned c=0;c<ch;++c)want[2+((uint64_t(pos)+f)%nh)*ch+c]=src[f*ch+c];
  sm8750_audio_copy_to_ring(ring.data()+2,nh,pos,src.data(),n,ch);C(ring==want);
 }
}
static void R12(){
 // Pull wrapped frames to a different buffer; reading doesn't clear the ring or touch output tail.
 for(unsigned nh:{1,2,7,33,7680})for(unsigned ch:{1,2,4})
 for(unsigned pos:{0u,nh-1,nh+2})for(unsigned n:{0u,1u,nh/2,nh,nh+4}){
  std::vector<int16_t> ring(nh*ch),dst(n*ch+6,-77),want=dst;
  for(unsigned i=0;i<ring.size();++i)ring[i]=int16_t(i%19717+1);
  auto original=ring;
  for(unsigned f=0;f<n;++f)for(unsigned c=0;c<ch;++c)want[3+f*ch+c]=original[((uint64_t(pos)+f)%nh)*ch+c];
  sm8750_audio_copy_from_ring(dst.data()+3,ring.data(),nh,pos,n,ch);
  C(dst==want);C(ring==original);
 }
}
static void R13(){
 // Consumed speaker frames must be silenced once; a following read of the unconsumed span isn't affected.
 for(unsigned nh:{1,3,11,7680})for(unsigned ch:{1,2,4})
 for(unsigned pos:{0u,nh-1,nh+1})for(unsigned n:{0u,1u,nh/2,nh,nh+7}){
  std::vector<int16_t> ring(nh*ch+4,3194),want=ring;
  for(unsigned f=0;f<n;++f)for(unsigned c=0;c<ch;++c)want[2+((uint64_t(pos)+f)%nh)*ch+c]=0;
  sm8750_audio_zero_ring(ring.data()+2,nh,pos,n,ch);C(ring==want);
  sm8750_audio_zero_ring(ring.data()+2,nh,pos,n,ch);C(ring==want);
 }
}
static void R14(){
 // IOAudio2 input slider encodings: distinguish legal Float32/Float64 scalar from raw integer,
 // with representable dyadic values deliberately away from decimal rounding ties.
 for(unsigned k=0;k<=64;++k){
  double d=k/64.0;float f=float(d);int ref=int(std::floor(d*100+0.5));
  C(sm8750_audio_control_decode(1,1,std::bit_cast<uint64_t>(d))==ref);
  C(sm8750_audio_control_decode(1,1,std::bit_cast<uint32_t>(f))==ref);
 }
 for(double d:{-0.25,-1.,1.25,2.,double(INFINITY),-double(INFINITY)}) C(sm8750_audio_control_decode(1,1,std::bit_cast<uint64_t>(d))==-1);
}
static void R15(){
 // The speaker stays integer-only; source-specific mute maps and property keys are not interchanged.
 for(unsigned n=0;n<130;++n){C(sm8750_audio_control_decode(0,1,n)==(n<=100?int(n):-1));
  C(sm8750_audio_control_decode(0,2,n)==(n<=1?int(n):-1));
  C(sm8750_audio_control_decode(1,2,n)==(n<=100?int(n!=0):-1));
 }
 C(sm8750_audio_control_decode(0,1,std::bit_cast<uint64_t>(0.5))==-1);
 C(std::strcmp(sm8750_audio_level_key(1),"sm8750-audio-input-level")==0);
 C(std::strcmp(sm8750_audio_level_key(0),"sm8750-audio-volume")==0);
 C(std::strcmp(sm8750_audio_mute_key(1),"sm8750-audio-input-mute")==0);
 C(std::strcmp(sm8750_audio_mute_key(0),"sm8750-audio-mute")==0);
}
template<unsigned N> static void replayRing(){
 erhai::RxRing<unsigned,N> r{};std::deque<unsigned> ref;unsigned drops=0;uint32_t seed=N;
 for(unsigned i=0;i<1024;++i){seed=1664525u*seed+1013904223u;
  if((seed>>24)%5<3){auto *p=r.reserve();bool space=ref.size()<N;C(bool(p)==space);
   if(space){*p=i;ref.push_back(i);r.commit();}else ++drops;
  }else {unsigned out=UINT32_MAX;C(r.pop(out)==!ref.empty());if(!ref.empty()){C(out==ref.front());ref.pop_front();}else C(out==UINT32_MAX);}
  C(r.count==ref.size()&&r.dropped==drops);
 }
 while(!ref.empty()){unsigned a=0;C(r.pop(a)&&a==ref.front());ref.pop_front();}
 C(!r.count&&r.dropped==drops);
}
static void R16(){replayRing<1>();replayRing<3>();replayRing<8>();replayRing<17>();}
static void R17(){
 // Repeated same state isn't a link transition, including a real counter wrap.
 for(uint32_t start:{0u,77u,UINT32_MAX-2,UINT32_MAX}){
  erhai::DspLink l;l.downs=start;bool current=false;uint64_t downs=start;
  for(unsigned i=0;i<256;++i){
   bool next=((i/3)%2)!=0;C(l.state(next)==(next!=current));
   if(current&&!next)++downs;current=next;C(l.up==next && l.downs==uint32_t(downs));
  }
 }
}
static void R18(){
 // Fatal generation rollover blocks resume until an observed new link; the same sample must not create a second Back.
 for(uint32_t fatal:{1u,UINT32_MAX-1,UINT32_MAX}){
  erhai::DspLink l;erhai::DspSession s;l.state(true);
  C(s.observe(l,fatal,false)==erhai::DspSession::Back);
  C(s.observe(l,fatal+1,true)==erhai::DspSession::Lost);
  for(unsigned n=0;n<32;++n)C(s.observe(l,fatal+1,false)==erhai::DspSession::None&&s.down);
  l.state(false);C(s.observe(l,fatal+1,false)==erhai::DspSession::None&&s.down);
  l.state(true);C(s.observe(l,fatal+1,false)==erhai::DspSession::Back&&!s.down);
  C(s.observe(l,fatal+1,false)==erhai::DspSession::None);
 }
}
static void R19(){
 // An unconfirmed close carries its original map through failed cleanup; explicit new-session reset clears it.
 for(unsigned h:{0x77u,0x1234u,0u})for(unsigned flags=0;flags<8;++flags){
  erhai::GraphLeftovers g;ArSeq s{};s.handle=h;s.undo_errors=1;g.closed(s);
  C(g.uncertain&&g.handle==h);
  s.dsp_down=flags&1;s.timeouts=flags&2;s.undo_errors=(flags&4)?2:0;
  g.cleaned(s);
  bool uncertain=s.dsp_down||s.timeouts;
  C(g.uncertain==uncertain&&g.handle==(uncertain?h:0));
  g.reset();C(!g.uncertain&&g.handle==0);
 }
}
static void R20(){
 // Probe retries are required only for the local amplifier error or failed undo; all other graph errors leave readiness intact.
 for(int error=ArSeqOk;error<=ArSeqErrAnswer;++error)for(unsigned undo:{0,1,3}){
  erhai::Amplifiers a;a.probed(true);ArSeq s{};s.error=error;s.undo_errors=undo;
  a.closed(s);C(a.probeAtOpen()==(error==ArSeqErrLocal||undo!=0));
  a.probed(false);C(a.probeAtOpen());a.probed(true);C(!a.probeAtOpen());
 }
}
static constexpr uint64_t base=0x100100000ull;
static constexpr uint32_t handle=77,port=AR_PORT_DATA,period=1920;
static ArPump pump(unsigned slots=8,unsigned depth=4,bool capture=false,uint32_t late=150){
 ArPump p;int rc=(capture?ar_pump_init_capture:ar_pump_init)(&p,base,handle,port,slots,period,depth,late);C(rc==0);return p;
}
static ArAnswer answer(const ArPump &p,unsigned i,uint32_t status=0,unsigned bytes=period,unsigned off=0){
 ArAnswer a{};a.opcode=p.capture?AR_OP_READ_DONE:AR_OP_WRITE_DONE;a.dst_port=p.port;a.src_port=AR_IID_CAP_SHMEM;
 a.src_domain=GPR_DOMAIN_ADSP;a.dst_domain=GPR_DOMAIN_APPS;a.address=p.base+i*p.period_bytes;a.handle=p.handle;a.token=p.token_base+i;a.status=status;a.payload_bytes=AR_READ_DONE_BYTES;a.data_bytes=bytes;a.offset=off;return a;
}
static void R21(){
 // A too-small caller output buffer must leave all transport ownership and ring bookkeeping unchanged.
 for(bool capture:{false,true})for(unsigned depth=1;depth<=8;++depth){
  auto p=pump(8,depth,capture);uint8_t b[GPR_MAX_PACKET]{};
  for(unsigned k=0;k<depth;++k){auto prior=p;C(ar_pump_write(&p,b,0,55)==0);C(std::memcmp(&prior,&p,sizeof p)==0);
   C(ar_pump_write(&p,b,sizeof b,55)>0);
  }
  auto prior=p;C(ar_pump_write(&p,b,sizeof b,56)==0);C(std::memcmp(&prior,&p,sizeof p)==0);
 }
}
static void R22(){
 // Timer compares elapsed milliseconds using wraparound; exactly late_ms isn't past deadline.
 for(bool capture:{false,true})for(uint32_t time:{0u,1u,UINT32_MAX-2,UINT32_MAX-99,UINT32_MAX})
 for(uint32_t late:{1u,3u,100u,250u}){
  auto p=pump(8,4,capture,late);uint8_t b[GPR_MAX_PACKET]{};C(ar_pump_write(&p,b,sizeof b,time)>0);
  C(ar_pump_check(&p,time)==0);C(ar_pump_check(&p,time+late)==0);C(ar_pump_check(&p,time+late+1)==-1&&p.late==1);
  ArAnswer a=answer(p,0);C(ar_pump_done(&p,&a)==1);C(ar_pump_check(&p,time+late+2)==0&&p.late==1);
 }
}
static void R23(){
 // Accepted short/zero capture periods aggregate real byte and offset statistics across an entire slot wrap.
 for(unsigned i=0;i<8;++i){
  auto p=pump(4,4,true);uint8_t b[GPR_MAX_PACKET]{};
  uint64_t total=0;uint32_t minB=UINT32_MAX,maxB=0,minO=UINT32_MAX,maxO=0,shorts=0,zero=0;
  for(unsigned n=0;n<32;++n){
   unsigned slot=n%4,bytes=((n+i)%5)*400,off=((n+i)%3)*100;C(ar_pump_write(&p,b,sizeof b,n)>0);
   auto a=answer(p,slot,0,bytes,off);C(ar_pump_done(&p,&a)==1);
   total+=bytes;minB=std::min(minB,bytes);maxB=std::max(maxB,bytes);minO=std::min(minO,off);maxO=std::max(maxO,off);
   shorts+=bytes<period;zero+=bytes==0;
   C(p.returned==n+1&&p.returned_bytes==total&&p.min_bytes==minB&&p.max_bytes==maxB&&p.min_offset==minO&&p.max_offset==maxO&&p.short_returns==shorts&&p.zero_returns==zero);
  }
 }
}
static void R24(){
 // Independent ring model: don't skip a busy next slot even when completions come out of order, across depth and capacity.
 for(unsigned slots=2;slots<=16;++slots)for(unsigned depth=1;depth<=slots;++depth){
  auto p=pump(slots,depth);std::array<bool,16> used{};unsigned next=0,busy=0,sent=0,done=0;uint32_t rng=slots*17+depth;uint8_t b[GPR_MAX_PACKET]{};
  for(unsigned k=0;k<256;++k){
   rng=rng*1664525u+1013904223u;unsigned head=busy<depth&&!used[next]?next:UINT32_MAX;
   C(ar_pump_free_slot(&p)==(head==UINT32_MAX?-1:int(head)));
   if(rng&1){unsigned got=ar_pump_write(&p,b,sizeof b,k);C(bool(got)==(head!=UINT32_MAX));
    if(head!=UINT32_MAX){used[next]=true;next=(next+1)%slots;++busy;++sent;}
   }else{unsigned slot=(rng>>7)%slots;if(used[slot]){auto a=answer(p,slot);C(ar_pump_done(&p,&a)==1);used[slot]=false;--busy;++done;}}
   C(p.next==next&&p.in_flight==busy&&p.sent==sent&&p.returned==done);
   for(unsigned i=0;i<slots;++i)C(bool(p.busy[i])==used[i]);
  }
 }
}
static void R25(){
 // A normal firmware-declared period failure returns ownership but must not increment successful delivery statistics.
 for(bool capture:{false,true})for(unsigned status:{1,5,7,42}){
  auto p=pump(4,4,capture);uint8_t b[GPR_MAX_PACKET]{};
  for(unsigned i=0;i<4;++i)C(ar_pump_write(&p,b,sizeof b,i)>0);
  auto a=answer(p,2,status);C(ar_pump_done(&p,&a)==-1);
  C(!p.busy[2]&&p.in_flight==3&&p.returned==0&&p.returned_bytes==0&&p.errors==1&&p.last_status==status);
  a=answer(p,0);C(ar_pump_done(&p,&a)==1&&p.in_flight==2&&p.returned==1&&p.errors==1);
 }
}
struct Log {std::vector<int> calls;int wait=0,fail=0;unsigned ticks=0;};
static Log &logOf(const ArSeq *s){return *static_cast<Log*>(s->context);}
static int local0(const ArSeq *s){logOf(s).calls.push_back(10);return 0;}
static int local1(const ArSeq *s){auto &l=logOf(s);l.calls.push_back(11);if(l.wait){--l.wait;return ArLocalPending;}return l.fail?ArSeqErrLocal:0;}
static int local2(const ArSeq *s){logOf(s).calls.push_back(12);return 0;}
static int undo0(const ArSeq *s){logOf(s).calls.push_back(20);return 0;}
static int undo1(const ArSeq *s){auto &l=logOf(s);l.calls.push_back(21);if(l.wait){--l.wait;return ArLocalPending;}return l.fail?ArSeqErrLocal:0;}
static int undo2(const ArSeq *s){logOf(s).calls.push_back(22);return 0;}
static uint32_t dummyBuild(const ArSeq *s,uint8_t *b,uint32_t cap,uint32_t tok){auto &l=logOf(s);l.calls.push_back(30);if(!cap)return 0;b[0]=uint8_t(tok);return 1;}
static uint32_t dummyUndo(const ArSeq *s,uint8_t *,uint32_t,uint32_t){logOf(s).calls.push_back(40);return 1;}
static ArStep local(const char *name,ArLocal f,ArLocal r){ArStep x{};x.name=name;x.local=f;x.undo_local=r;return x;}
static ArSeq begin(Log &l,const ArStep *steps,unsigned n){ArSeq s;ar_seq_init(&s,steps,n,11,12,0x1000,&l);return s;}
static std::array<ArStep,3> localsteps(){return {local("alpha",local0,undo0),local("beta",local1,undo1),local("gamma",local2,undo2)};}
static void R26(){
 // An in-flight local callback must settle before any reverse callback; cancellation never starts later forward work.
 for(int cycles=1;cycles<8;++cycles){Log l;l.wait=cycles;auto st=localsteps();auto s=begin(l,st.data(),st.size());uint8_t b[8]{};
  C(ar_seq_next(&s,b,sizeof b)==0&&s.local_pending&&s.done==1);ar_seq_abort(&s,ArSeqErrAbort,0);
  for(int i=1;i<cycles;++i){C(ar_seq_next(&s,b,sizeof b)==0&&s.local_pending&&s.done==1);}
  C(ar_seq_next(&s,b,sizeof b)==0&&s.state==ArSeqFailed&&s.error==ArSeqErrAbort);
  std::vector<int> ref{10};ref.insert(ref.end(),size_t(cycles+1),11);ref.push_back(21);ref.push_back(20);C(l.calls==ref);
 }
}
static void R27(){
 // A reverse callback pending for multiple turns owns exactly one undo step; after it fails, earlier cleanup still runs.
 for(int cycles=1;cycles<8;++cycles){Log l;auto st=localsteps();auto s=begin(l,st.data(),st.size());uint8_t b[8]{};
  C(ar_seq_next(&s,b,sizeof b)==0&&s.state==ArSeqUp);l.wait=cycles;l.fail=1;ar_seq_stop(&s);
  for(int i=0;i<cycles;++i){C(ar_seq_next(&s,b,sizeof b)==0&&s.state==ArSeqUnwinding&&s.undo_next==2);}
  C(ar_seq_next(&s,b,sizeof b)==0&&s.state==ArSeqDown&&s.undo_errors==1);
  std::vector<int> ref{10,11,12,22};ref.insert(ref.end(),size_t(cycles+1),21);ref.push_back(20);C(l.calls==ref);
 }
}
static void R28(){
 // A local start that partially failed is cleaned up, not treated as if it never ran.
 Log l;l.fail=1;auto st=localsteps();auto s=begin(l,st.data(),st.size());uint8_t b[8]{};
 C(ar_seq_next(&s,b,sizeof b)==0&&s.state==ArSeqFailed&&s.failed_step==1&&s.error==ArSeqErrLocal);
 C(l.calls==std::vector<int>({10,11,21,20}));C(s.undo_errors==1&&s.done==1&&s.timed_out_step==1);
}
static void R29(){
 // Stop from running is reverse order exactly once, even if timer/late caller keeps polling.
 for(unsigned n:{1,2,3}){Log l;auto st=localsteps();auto s=begin(l,st.data(),n);uint8_t b[8]{};
  C(ar_seq_next(&s,b,sizeof b)==0&&s.state==ArSeqUp);ar_seq_stop(&s);
  C(ar_seq_next(&s,b,sizeof b)==0&&s.state==ArSeqDown);
  std::vector<int> ref;for(unsigned i=0;i<n;++i)ref.push_back(10+i);for(unsigned i=n;i>0;--i)ref.push_back(20+i-1);
  for(unsigned i=0;i<32;++i){ar_seq_timeout(&s);ar_seq_abort(&s,ArSeqErrAbort,0);C(ar_seq_next(&s,b,sizeof b)==0&&s.state==ArSeqDown&&l.calls==ref);}
 }
}
static void R30(){
 // On link loss while a DSP operation is pending, never attempt a remote undo and still release ordinary local callbacks.
 for(bool abortWaiting:{false,true}){Log l;auto st=localsteps();st[1].build=dummyBuild;st[1].undo_local=nullptr;st[1].undo=dummyUndo;
  uint8_t b[8]{};auto s=begin(l,st.data(),st.size());
  C(ar_seq_next(&s,b,sizeof b)==1&&s.state==ArSeqWaiting);
  if(!abortWaiting){ar_seq_timeout(&s);C(s.state==ArSeqUnwinding);}
  ar_seq_abort(&s,ArSeqErrDspDown,1);C(!ar_seq_next(&s,b,sizeof b)&&s.state==ArSeqFailed&&s.dsp_down);
  C(l.calls==std::vector<int>({10,30,20}));
 }
}
int main(int argc,char **argv){
 if(argc!=2)return 3;round_no=unsigned(std::strtoul(argv[1],nullptr,10));
 switch(round_no){
#define RUN(n) case n:R##n();break
 RUN(11);RUN(12);RUN(13);RUN(14);RUN(15);RUN(16);RUN(17);RUN(18);RUN(19);RUN(20);
 RUN(21);RUN(22);RUN(23);RUN(24);RUN(25);RUN(26);RUN(27);RUN(28);RUN(29);RUN(30);
#undef RUN
 default:return 3;}
 std::printf("{\"round\":%u,\"checks\":%u,\"mismatches\":%u}\n",round_no,checks,bad);return bad?2:0;
}
