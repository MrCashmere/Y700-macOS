// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Only ordinary Bluetooth H4 framing, software TTY decisions and LE scan flow.
// All packets/bytes synthetic; no socket, UART, radio, real identity, or device.
#include "HciH4.h"
#include "ErhaiBtHciShim.h"
#include "Sm8750BtTtyState.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
using namespace sm8750bt;
using B=std::vector<uint8_t>;
using Shim=ErhaiBtHciShim;
static unsigned checks, mismatches;
#define TEST(x) do { ++checks; if (!(x)) { if(mismatches<4) std::fprintf(stderr,"comparison failed line %d\n",__LINE__); ++mismatches; }} while(false)
struct Packet {uint8_t type;B body; bool operator==(const Packet &)const=default;};
static auto collector(std::vector<Packet>&out){
 return [&out](uint8_t type,const uint8_t*p,size_t n){out.push_back({type,n?B(p,p+n):B{}});};
}
// 61: exact little endian ACL header + flags and byte-copy contract at common
// MTUs, including a 2064-byte audio/video payload; guard the extra output byte.
static void r61(){
 for(unsigned h:{0u,1u,127u,256u,0xeffu})for(unsigned flags:{0u,1u,2u,4u,15u})for(unsigned n:{0u,1u,27u,251u,1021u,2064u}){
  B payload(n);for(unsigned i=0;i<n;i++)payload[i]=uint8_t(i*17+13);B out(6+n,0xa5);
  unsigned packed=(flags<<12)|h;
  B expected{2,uint8_t(packed%256),uint8_t(packed/256),uint8_t(n%256),uint8_t(n/256)};expected.insert(expected.end(),payload.begin(),payload.end());
  TEST(h4Acl(out.data(),5+n,uint16_t(h),uint8_t(flags),payload.data(),uint16_t(n))==n+5);
  TEST(std::equal(expected.begin(),expected.end(),out.begin()) && out.back()==0xa5);
  B untouched(6+n,0xa5);
  TEST(h4Acl(untouched.data(),4+n,uint16_t(h),uint8_t(flags),payload.data(),uint16_t(n))==0 && untouched==B(6+n,0xa5));
 }
}
// 62: mixed H4 indicators switch header length correctly; bytes fc/fd/fe
// between packets are sleep messages but identical bytes in normal data aren't.
static void r62(){
 std::vector<Packet> expected={{0xfc,{}},{1,{1,0x10,3,0xfc,0xfd,0xfe}},
  {2,{7,0,3,0,0xfe,0xfc,0xfd}},{0xfd,{}},{3,{8,0,3,0xfc,0xfe,0xfd}},
  {4,{0xff,3,0xfd,0xfe,0xfc}},{0xfe,{}},{5,{9,0,3,0xc0,0xfc,0xfe,0xfd}}};
 B wire;
 for(auto&p:expected){wire.push_back(p.type);wire.insert(wire.end(),p.body.begin(),p.body.end());}
 for(unsigned a=1;a<=wire.size();a++)for(unsigned b=1;b<=wire.size();b++){
  H4Decoder d;std::vector<Packet> got;size_t i=0;bool first=true;
  while(i<wire.size()){
   size_t n=std::min<size_t>(first?a:b,wire.size()-i);first=!first;
   TEST(d.feed(wire.data()+i,n,collector(got))==n);i+=n;
  }
  TEST(got==expected && d.idle());
  const auto& s=d.stats();TEST(s.packets==5 && s.ibs==3 && s.bytes==wire.size() && !s.resyncs && !s.oversized);
 }
}
// 63: explicit decoder reset between sessions drops an incomplete body/header
// while maintaining cumulative accounting, never delivering phantom old data.
static void r63(){
 const B first{2,3,0,4,0,0x10,0x20,0x30,0x40},second{4,0x0e,4,1,1,0x10,0};
 for(unsigned cut=1;cut<first.size();cut++)for(unsigned split=1;split<=second.size();split++){
  H4Decoder d;std::vector<Packet> got;d.feed(first.data(),cut,collector(got));
  TEST(!d.idle() && got.empty() && d.stats().bytes==cut);
  d.reset();TEST(d.idle() && d.stats().bytes==cut);
  for(size_t i=0;i<second.size();i+=split)d.feed(second.data()+i,std::min<size_t>(split,second.size()-i),collector(got));
  TEST(got.size()==1 && got[0].type==4 && got[0].body==B(second.begin()+1,second.end()) && d.stats().packets==1 && d.stats().bytes==cut+second.size());
 }
}
// 64: Command Status and Complete have different field offsets; ordinary
// opcode/status/credit combinations, varied return-byte quantities, round-trip.
static void r64(){
 for(unsigned op:{0x1001u,0x1005u,0x2003u,0x2041u,0x2042u})for(unsigned credit:{0u,1u,2u,4u})for(unsigned status:{0u,0x0cu,0x12u})for(unsigned n:{1u,3u,7u}){
  B cc{0x0e,uint8_t(3+n),uint8_t(credit),uint8_t(op),uint8_t(op>>8),uint8_t(status)};cc.resize(5+n,0x42);
  B cs{0x0f,4,uint8_t(status),uint8_t(credit),uint8_t(op),uint8_t(op>>8)};
  CommandComplete c;CommandStatus s;
  TEST(parseCommandComplete(cc.data(),cc.size(),c)&&c.ncmd==credit&&c.opcode==op&&c.retLen==n&&c.ret[0]==status&&c.ret==cc.data()+5);
  TEST(parseCommandStatus(cs.data(),cs.size(),s)&&s.ncmd==credit&&s.opcode==op&&s.status==status);
  TEST(!parseCommandComplete(cs.data(),cs.size(),c)&&!parseCommandStatus(cc.data(),cc.size(),s));
 }
}
// 65: buffered bytes remain drainable during close even if the producer has
// stopped; absence of bytes distinguishes boot pending from terminal I/O error.
static void r65(){
 for(bool open:{false,true})for(bool closing:{false,true})for(int boot:{-2,-1,0,1,5})for(bool nonblock:{false,true})for(unsigned ready:{0u,1u,17u,1024u}){
  int err=999;auto a=sm8750_bt_tty_read_step(open,closing,boot,nonblock,ready,&err);
  auto want=SM8750_BT_TTY_BLOCK;int e=0;
  if(ready)want=SM8750_BT_TTY_READY;
  else if(!open||closing){want=SM8750_BT_TTY_ERR;e=ENXIO;}
  else if(boot>0){want=SM8750_BT_TTY_ERR;e=EIO;}
  else if(nonblock){want=SM8750_BT_TTY_ERR;e=EAGAIN;}
  TEST(a==want&&err==e);
 }
}
// 66: TTY writes require enough bytes for the whole pending software request;
// exact fit, no fit, pending readiness, closed terminal states.
static void r66(){
 for(bool open:{false,true})for(bool closing:{false,true})for(int boot:{-1,0,1})for(bool nonblock:{false,true})
 for(unsigned cap:{1u,64u,1024u})for(unsigned tx:{0u,1u,63u,64u,1023u,1024u})for(unsigned need:{1u,2u,16u,64u}){
  if(tx>cap)continue;
  int err=999;auto a=sm8750_bt_tty_write_step(open,closing,boot,nonblock,need,tx,cap,&err);
  int e=0;auto want=SM8750_BT_TTY_BLOCK;
  if(!open||closing){e=ENXIO;want=SM8750_BT_TTY_ERR;}
  else if(boot>0){e=EIO;want=SM8750_BT_TTY_ERR;}
  else if(!boot&&uint64_t(tx)+need<=cap)want=SM8750_BT_TTY_READY;
  else if(nonblock){e=EAGAIN;want=SM8750_BT_TTY_ERR;}
  TEST(a==want&&err==e);
 }
}
// 67: readiness must wake the blocking caller for a terminal condition and
// agree with immediate 1-byte read/write otherwise; a pending boot is not
// writable, but buffered receive data remains readable.
static void r67(){
 for(bool open:{false,true})for(bool closing:{false,true})for(int boot:{-2,-1,0,1,2})
 for(unsigned rx:{0u,1u,64u})for(unsigned tx:{0u,1u,32u,64u}){
  int e1=0,e2=0;auto read=sm8750_bt_tty_read_step(open,closing,boot,false,rx,&e1);
  auto write=sm8750_bt_tty_write_step(open,closing,boot,false,1,tx,64,&e2);
  TEST(sm8750_bt_tty_select_ready(open,closing,boot,false,rx,tx,64)==(read!=SM8750_BT_TTY_BLOCK));
  TEST(sm8750_bt_tty_select_ready(open,closing,boot,true,rx,tx,64)==(write!=SM8750_BT_TTY_BLOCK));
 }
}
// 68: actual shim reply ring: after repeated wrap and partial delivery, bytes
// remain in exact FIFO order; a non-fitting write leaves the existing queue.
static void r68(){
 for(unsigned stride:{1u,7u,31u,127u})for(unsigned quota:{1u,7u,32u,1024u}){
  Shim s;std::vector<uint8_t> reference,got;
  uint32_t rand=0xc6ab1347+stride;size_t delivered=0;
  for(unsigned step=0;step<320;step++){
   rand=rand*1664525+1013904223;unsigned n=(rand>>16)%stride+1;B b(n);
   for(unsigned j=0;j<n;j++)b[j]=uint8_t(step*13+j);
   bool fits=(reference.size()-delivered+n<=Shim::kRxBufBytes);
   TEST(s.enqueueRx(b.data(),b.size())==fits);if(fits)reference.insert(reference.end(),b.begin(),b.end());
   if(step%3==0){unsigned budget=quota;size_t before=got.size();
    auto count=s.drainRx([&](const uint8_t*p,size_t z){size_t take=std::min<size_t>(z,budget);got.insert(got.end(),p,p+take);budget-=unsigned(take);return take;});
    delivered+=count;TEST(count==got.size()-before && got==B(reference.begin(),reference.begin()+delivered));
   }
   TEST(s.rxAvailable()==reference.size()-delivered);
  }
  s.drainRx([&](const uint8_t*p,size_t z){got.insert(got.end(),p,p+z);return z;});TEST(got==reference&&!s.rxAvailable());
 }
}
static unsigned le(const uint8_t*p){return p[0]|unsigned(p[1])<<8;}
static int pull(Shim& s){return s.pullFrame([](uint8_t*,uint32_t){return 0u;});}
static B cc(unsigned op,unsigned status){return {4,0x0e,4,1,uint8_t(op),uint8_t(op>>8),uint8_t(status)};}
static B drain(Shim&s){
 B out;s.drainRx([&](const uint8_t*p,size_t z){out.insert(out.end(),p,p+z);return z;});return out;
}
static void deviceReply(Shim&s,const B&pkt){
 TEST(s.forwardRealRx(pkt.data(),pkt.size(),[](const uint8_t*,size_t z){return z;})==pkt.size());
}
// 69: SRS translation geometry is bounded (minimum 2.5ms, fallback 10ms,
// window not greater than interval), preserves little endian timing and only
// applies the desired duplicate mode on the final standard enable.
static void r69(){
 for(unsigned iv:{0u,3u,4u,5u,0x10u,0x101u,0xffffu})for(unsigned win:{0u,3u,4u,0x10u,0x203u,0xffffu})for(unsigned dup:{0u,1u,2u,3u})for(bool active:{false,true}){
  Shim s;s.leScanActive=active;s.startSrsScanTranslation(1,1,uint8_t(dup),1,0,0,uint16_t(iv),uint16_t(win));
  if(active){TEST(s.txBuf[1]==0x42&&s.txBuf[4]==0);s.consumeForwarded();deviceReply(s,cc(0x2042,0));TEST(pull(s)==1&&!s.leScanActive);}
  unsigned expectI=iv<4?16:iv,expectW=win<4?16:win;expectW=std::min(expectI,expectW);
  TEST(s.txHave==12&&s.txBuf[1]==0x41&&le(s.txBuf+8)==expectI&&le(s.txBuf+10)==expectW&&s.txBuf[6]==1);
  s.consumeForwarded();deviceReply(s,cc(0x2041,0));TEST(pull(s)==1&&s.txBuf[1]==0x42&&s.txBuf[4]==1&&s.txBuf[5]==(dup>2?1:dup));
  s.consumeForwarded();deviceReply(s,cc(0x2042,0));TEST(s.leScanActive&&!s.translating()&&drain(s)==B({4,0x0e,6,1,0xd0,0xfd,0,4,1}));
 }
}
// 70: unrelated complete event during a translated scan is passed through
// under short delivery; a rejected disable or parameter change stops later
// synthetic commands and reports failure exactly once.
static void r70(){
 for(bool initial:{false,true})for(unsigned phase:{0u,1u,2u})for(unsigned limit=1;limit<=7;++limit){
  if(!initial&&phase==0)continue;
  Shim s;s.leScanActive=initial;s.startSrsScanTranslation(1,true,1,0,0,0,0x40,0x20);
  unsigned cursor=initial?0:1;unsigned op=cursor==1?0x2041:0x2042;
  for(;cursor<phase;++cursor){s.consumeForwarded();deviceReply(s,cc(op,0));TEST(pull(s)==1);op=cursor+1==1?0x2041:0x2042;}
  s.consumeForwarded();
  B other=cc(0x1001,0),host;size_t in=0;
  for(unsigned loops=0;loops<16&&(in<other.size()||s.hasDrainableRx());++loops){
   in+=s.forwardRealRx(other.data()+in,other.size()-in,[&](const uint8_t*p,size_t n){
     size_t z=std::min<size_t>(n,limit);host.insert(host.end(),p,p+z);return z;
   });
  }
  TEST(in==other.size()&&host==other&&s.translating()&&!s.hasTxWork(false));
  deviceReply(s,cc(op,0x0c));
  TEST(!s.translating()&&!s.hasTxWork(false)&&s.leScanActive==(initial&&phase==0));
  TEST(drain(s)==B({4,0x0e,6,1,0xd0,0xfd,0x0c,4,1}));TEST(drain(s).empty());
 }
}
int main(int argc,char**argv){
 if(argc!=2)return 64;
 switch(std::atoi(argv[1])){case 61:r61();break;case 62:r62();break;case 63:r63();break;case 64:r64();break;case 65:r65();break;case 66:r66();break;case 67:r67();break;case 68:r68();break;case 69:r69();break;case 70:r70();break;default:return 64;}
 std::printf("{\"checks\":%u,\"mismatches\":%u}\n",checks,mismatches);return mismatches?2:0;
}
