// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Offline portable production functions: no OS, device, USB, or network operations.
#include "WifiNet.h"
#include "Ncm.h"
#include "UsbDescriptors.h"
#include <vector>
#include <deque>
#include <array>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
using namespace sm8750wifi;
namespace n=sm8750usb::ncm;
using Bytes=std::vector<uint8_t>;
static unsigned checks=0,mismatches=0;
static void ck(bool ok,int line){++checks;if(!ok){++mismatches;if(mismatches<=8)std::fprintf(stderr,"mismatch line %d\n",line);}}
#define C(x) ck((x),__LINE__)
static Bytes packet(unsigned len,unsigned id){Bytes a(len);for(unsigned i=0;i<len;++i)a[i]=uint8_t(id*13+i*17);return a;}
struct Q {
 std::vector<NetFrame> storage;NetQueue q;
 explicit Q(unsigned s):storage(s){q.slot=storage.data();q.slots=s;}
 NetOffer put(unsigned id=7,unsigned len=32,bool open=true,bool retry=false,bool success=true,unsigned flags=0,unsigned* calls=nullptr){
  return netOffer(q,open,NetTraffic::data,retry,len,[&](NetFrame& f){if(calls)++*calls;auto p=packet(len,id);std::copy(p.begin(),p.end(),f.bytes);return success;},flags);}
 void fill(unsigned k){for(unsigned i=0;i<k;++i)C(put(i)==NetOffer::queued);}
};
static unsigned cap(unsigned slots){return slots<2?0:slots==2?1:slots-2;}
static void wifi(unsigned id){
 switch(id){
 case 191: // Ordinary frame count is capped independently of the sentinel.
  for(unsigned s:{0u,1u,2u,3u,4u,7u,32u,512u}){Q a(s);a.fill(cap(s));unsigned calls=0;C(a.put(1,60,true,false,true,0,&calls)==NetOffer::full);C(calls==0);C(a.q.full==1&&a.q.dataCount==cap(s)&&netQueueCount(a.q)==cap(s));}
  break;
 case 192: // Failed producer copy never publishes; reusing the same ring location works.
  for(unsigned s:{3u,4u,8u,17u})for(unsigned h=0;h<2*s;++h){Q a(s);for(unsigned k=0;k<h;++k){C(a.put(k)==NetOffer::queued);netQueuePop(a.q,true);}a.fill(cap(s)-1);const auto before=a.q;C(a.put(3,46,true,false,false)==NetOffer::badFrame);C(a.q.head==before.head&&a.q.tail==before.tail&&a.q.dataCount==before.dataCount&&a.q.queued==before.queued&&a.q.highWater==before.highWater&&a.q.full==before.full);C(a.put(9,46)==NetOffer::queued);for(unsigned i=0;i<cap(s)-1;++i)netQueuePop(a.q,true);auto p=packet(46,9);auto *f=netQueuePeek(a.q);C(f&&f->length==46&&std::equal(p.begin(),p.end(),f->bytes));}
  break;
 case 193: // Backpressure resume threshold and exactly-once edge.
  for(unsigned s=2;s<=40;++s){Q a(s);a.fill(cap(s));C(a.put(0,14,true,true)==NetOffer::retry);for(unsigned remaining=cap(s);;--remaining){bool expected=remaining==cap(s)/2;C(netQueueResume(a.q)==expected);C(!netQueueResume(a.q));C(a.q.stalled==(remaining>cap(s)/2));if(!remaining)break;netQueuePop(a.q,true);}}
  break;
 case 194: // Copy does not execute for down/bad length/full. Frame length boundaries.
  for(unsigned s:{0u,2u,4u,512u})for(unsigned len:{0u,13u,14u,1514u,unsigned(SM8750_WIFI_NET_FRAME_MAX),unsigned(SM8750_WIFI_NET_FRAME_MAX)+1})for(bool open:{false,true}){Q a(s);unsigned count=0;auto expected=!open?NetOffer::down:len<14||len>SM8750_WIFI_NET_FRAME_MAX?NetOffer::badFrame:s<2?NetOffer::full:NetOffer::queued;C(a.put(1,len,open,false,true,0,&count)==expected);C(count==unsigned(expected==NetOffer::queued));C(a.q.full==unsigned(expected==NetOffer::full));C(a.q.queued==unsigned(expected==NetOffer::queued));}
  break;
 case 195: // Independent deque FIFO, sent/dropped totals and high water across wraps.
  for(unsigned s:{2u,3u,5u,11u,512u}){Q a(s);std::deque<Bytes> expected;unsigned queued=0,full=0,sent=0,drop=0,high=0;uint32_t rng=0xabcdef12;
   for(unsigned k=0;k<2200;++k){rng=rng*1664525u+1013904223u;unsigned op=(rng>>16)%9,len=14+(rng%600);if(op<5){bool ok=expected.size()<cap(s);C((a.put(k,len)==NetOffer::queued)==ok);if(ok){expected.push_back(packet(len,k));++queued;high=std::max(high,unsigned(expected.size()));}else ++full;}
    else {const auto*f=netQueuePeek(a.q);C((f==nullptr)==expected.empty());if(f&&!expected.empty()){auto&p=expected.front();C(f->length==p.size()&&std::equal(p.begin(),p.end(),f->bytes));}bool ok=op<8;netQueuePop(a.q,ok);if(!expected.empty()){expected.pop_front();ok?++sent:++drop;}}
    C(netQueueCount(a.q)==expected.size()&&a.q.dataCount==expected.size());C(a.q.queued==queued&&a.q.full==full&&a.q.sent==sent&&a.q.dropped==drop&&a.q.highWater==high);}
  }break;
 case 196: // Empty/one/many wake condition through repeated ring cycles.
  for(unsigned s:{2u,3u,4u,16u,512u}){Q a(s);for(unsigned cycle=0;cycle<16;++cycle){C(!netQueueWake(a.q));unsigned top=std::min(cap(s),12u);for(unsigned i=1;i<=top;++i){C(a.put(i)==NetOffer::queued);C(netQueueWake(a.q)==(i==1));}for(unsigned i=top;i>0;--i){netQueuePop(a.q,true);C(netQueueWake(a.q)==(i==2));}}}
  break;
 case 197: // Bounded drain never consumes beyond empty/blocked or slice length.
  for(unsigned budget=0;budget<=32;++budget)for(unsigned stop=0;stop<=33;++stop)for(auto ending:{TxStep::empty,TxStep::blocked}){unsigned calls=0;auto outcome=netDrain(budget,[&]{return calls++==stop?ending:TxStep::advanced;});auto expect=(stop>=budget)?TxSlice::budget:ending==TxStep::empty?TxSlice::empty:TxSlice::blocked;C(outcome==expect);C(calls==std::min(budget,stop+1));}
  break;
 case 198: // Acquire denial does not call deliver or release; subsequent success acquires once.
  for(unsigned denied=0;denied<=31;++denied){unsigned acq=0,del=0,release=0;auto p=packet(32,1);{NetRxBatch batch([&]{return ++acq>denied;},[&](const uint8_t*,uint32_t,uint32_t){++del;return true;},[&](bool had){C(had);++release;});for(unsigned k=0;k<denied+5;++k)C(batch.deliver(p.data(),p.size(),0)==(k>=denied));C(acq==denied+1&&del==5&&release==0);}C(release==1);}
  break;
 case 199: // Successful acquire with all failed deliveries flushes false; flush resets state for next batch.
  for(unsigned failures=1;failures<=32;++failures){unsigned acq=0,del=0;std::vector<bool> flush;auto p=packet(32,1);{NetRxBatch batch([&]{++acq;return true;},[&](const uint8_t*,uint32_t,uint32_t){return ++del>failures;},[&](bool had){flush.push_back(had);});for(unsigned k=0;k<failures;++k)C(!batch.deliver(p.data(),p.size(),0));batch.flush();batch.flush();C(flush==std::vector<bool>{false});C(batch.deliver(p.data(),p.size(),0));C(acq==2&&del==failures+1);}C(flush.size()==2&&!flush[0]&&flush[1]);}
  break;
 case 200: // Clear drops only remaining frames, preserves history, resets stall, next frame masks checksum flags.
  for(unsigned s:{2u,4u,9u,64u})for(unsigned remove=0;remove<=cap(s);++remove){Q a(s);a.fill(cap(s));C(a.put(1,14,true,true)==NetOffer::retry);for(unsigned k=0;k<remove;++k)netQueuePop(a.q,true);netQueueClear(a.q);netQueueClear(a.q);C(a.q.dropped==cap(s)-remove&&a.q.sent==remove&&a.q.full==1&&a.q.highWater==cap(s)&&!a.q.stalled&&a.q.dataCount==0&&!netQueuePeek(a.q));C(a.put(55,14,true,false,true,0xff)==NetOffer::queued);C(netQueuePeek(a.q)->csumFlags==SM8750_WIFI_CSUM_MASK);}
  break;
 }
}
static uint16_t le16(const Bytes&b,unsigned p){return uint16_t(b[p]+256u*b[p+1]);}
static uint32_t le32(const Bytes&b,unsigned p){return uint32_t(le16(b,p))+65536u*le16(b,p+2);}
static unsigned align4(unsigned k){return ((k+3)/4)*4;}
static void usb(unsigned id){
 switch(id){
 case 201: // Byte ring full across uint32_t wrap, compare independent deque and lengths.
  for(unsigned size:{32u,64u,256u,1024u})for(uint32_t start:{0xfffffff0u,0xfffffffeu,0xffffffffu}){Bytes mem(size),out(size);n::FrameRing r{mem.data(),size,start,start};std::deque<Bytes> q;unsigned used=0;for(unsigned k=0;k<1200;++k){unsigned len=1+(k*73)% (size-1);auto p=packet(len,k);if(k%4!=3){bool ok=size-used>=len+2;C(r.put(p.data(),len)==ok);if(ok){q.push_back(p);used+=len+2;}}else if(!q.empty()){auto want=q.front();C(r.get(out.data(),out.size())==want.size());C(std::equal(want.begin(),want.end(),out.begin()));used-=want.size()+2;q.pop_front();}C(r.used()==used&&r.space()==size-used&&r.frames==q.size());C(r.peek()==(q.empty()?0:q.front().size()));}}
  break;
 case 202: // Second fragment copy refusal leaves existing frame intact, no phantom publish.
  for(unsigned size:{32u,64u,128u})for(unsigned cut=1;cut<12;++cut){Bytes mem(size),out(size);uint32_t tail=size-cut-12;n::FrameRing r{mem.data(),size,tail,tail};auto old=packet(8,2);C(r.put(old.data(),old.size()));auto h=r.head;unsigned calls=0;C(!r.putWith(16,[&](uint8_t*d,uint32_t,uint32_t len){std::fill(d,d+len,0x42);return ++calls==1;}));C(calls==2&&r.head==h&&r.frames==1);C(r.get(out.data(),out.size())==8&&std::equal(old.begin(),old.end(),out.begin()));auto p=packet(16,9);C(r.put(p.data(),p.size())&&r.get(out.data(),out.size())==16&&std::equal(p.begin(),p.end(),out.begin()));}
  break;
 case 203: // Too-small destination rejected without writing any byte, queued data retained.
  for(unsigned len=1;len<=260;++len)for(unsigned start:{0u,511u,0xfffffffdu}){Bytes mem(512),out(len+4,0xa5);n::FrameRing r{mem.data(),512,start,start};auto p=packet(len,len);C(r.put(p.data(),len));C(r.get(out.data(),len-1)==0&&r.frames==1&&r.peek()==len);C(std::all_of(out.begin(),out.end(),[](uint8_t x){return x==0xa5;}));C(r.get(out.data(),len)==len&&std::equal(p.begin(),p.end(),out.begin())&&out[len]==0xa5);}
  break;
 case 204: // Exact capacity (including 2-byte length), refusal of zero and >16-bit length.
  for(unsigned size:{16u,128u,65536u,131072u}){Bytes b(size);n::FrameRing r{b.data(),size};for(unsigned k:{0u,1u,14u,size-2,size-1,size,65535u,65536u,65537u})C(r.fits(k)==(k>0&&k<=65535&&uint64_t(k)+2<=size));unsigned len=std::min(65535u,size-2);auto p=packet(len,3);C(r.put(p.data(),len));C(r.space()==size-len-2);r.clear();C(r.space()==size&&r.frames==0);}
  break;
 case 205: // NTB exact room oracle over all four alignment residues and mixed datagram counts.
  for(unsigned capacity=2048;capacity<=2112;++capacity)for(unsigned initial=14;initial<30;++initial){Bytes mem(capacity+8,0xa5);n::NtbWriter w;w.begin(mem.data(),capacity);unsigned end=12,count=0;std::vector<unsigned> indices,lens;for(unsigned k=0;k<32;++k){unsigned at=align4(end),remaining=(capacity/4*4>=at+8+4*(count+2))?capacity/4*4-at-8-4*(count+2):0;C(w.offset()==at&&w.room()==remaining);unsigned len=initial+k*7;if(len>remaining)break;indices.push_back(at);lens.push_back(len);auto p=packet(len,k);std::copy(p.begin(),p.end(),mem.begin()+at);w.add(len);end=at+len;++count;}C(w.count()==count);unsigned length=w.finish(0x1234),ndp=align4(end);C(length==ndp+8+4*(count+1)&&le16(mem,8)==length&&le16(mem,10)==ndp);for(unsigned k=0;k<count;++k){C(le16(mem,ndp+8+4*k)==indices[k]&&le16(mem,ndp+10+4*k)==lens[k]);unsigned old=k?indices[k-1]+lens[k-1]:12;for(unsigned i=old;i<indices[k];++i)C(mem[i]==0);}for(unsigned p=end;p<ndp;++p)C(mem[p]==0);C(mem[length]==0xa5&&le16(mem,6)==0x1234);}
  break;
 case 206: // Reusing writer for a new block resets datagram table, never leaks prior block into new length.
  for(unsigned old=1;old<=32;++old)for(unsigned length:{14u,15u,63u,64u,1514u}){Bytes mem(16384,0xa5);n::NtbWriter w;w.begin(mem.data(),mem.size());for(unsigned j=0;j<old;++j){std::fill_n(mem.begin()+w.offset(),32,0x22);w.add(32);}C(w.finish(0xffff)>0);w.begin(mem.data(),2048);C(w.count()==0&&w.offset()==12&&w.finish(0)==0);auto fresh=packet(length,9);std::copy(fresh.begin(),fresh.end(),mem.begin()+w.offset());w.add(length);auto got=w.finish(0);unsigned ndp=align4(12+length);C(got==ndp+16&&le16(mem,6)==0&&le16(mem,ndp+4)==16&&le32(mem,ndp+12)==0);C(std::equal(fresh.begin(),fresh.end(),mem.begin()+12));}
  break;
 case 207: // Descriptor endpoint ownership: unique address, alternate settings, config speed.
  for(unsigned ports=1;ports<=3;++ports)for(bool high:{false,true})for(bool network:{false,true})for(unsigned type:{2u,7u}){Bytes b(512,0xa5);unsigned len=sm8750usb::configDescriptor(b.data(),b.size(),type,high,ports,network);unsigned iface=255,alt=255,declared=0,actual=0,interfaces=0;std::array<bool,256> eps{};C(le16(b,2)==len&&b[1]==type);for(unsigned p=9;p<len;p+=b[p]){C(b[p]>0&&p+b[p]<=len);if(b[p]==0)break;if(b[p+1]==4){if(iface!=255)C(declared==actual);iface=b[p+2];alt=b[p+3];declared=b[p+4];actual=0;if(alt==0)++interfaces;}if(b[p+1]==5){++actual;auto ep=b[p+2];C(!eps[ep]);eps[ep]=true;C(le16(b,p+4)==(b[p+3]==2?(high?512:64):16));}}C(actual==declared&&interfaces==2*ports+2*unsigned(network)&&b[4]==interfaces);C(b[len]==0xa5);}
  break;
 case 208: // Descriptor string ASCII->UTF16 LE, language and unavailable index, every truncation length.
  for(unsigned index=0;index<11;++index)for(unsigned cap=0;cap<=64;++cap){Bytes out(cap+1,0xa5),expect;if(index==0)expect={4,3,9,4};else if(index<sm8750usb::kStringCountAcm){std::string s=sm8750usb::kStrings[index];expect={uint8_t(2+s.size()*2),3};for(char c:s){expect.push_back(uint8_t(c));expect.push_back(0);}}auto got=sm8750usb::stringDescriptor(out.data(),cap,index);C(got==expect.size());C(std::equal(expect.begin(),expect.begin()+std::min<size_t>(cap,expect.size()),out.begin()));C(out[cap]==0xa5);}
  break;
 case 209: // Descriptor requests of 4..full+1 bytes produce exact prefix and never touch tail.
  for(unsigned ports=1;ports<=3;++ports)for(bool high:{false,true})for(bool network:{false,true}){Bytes ref(512,0x5a);unsigned len=sm8750usb::configDescriptor(ref.data(),ref.size(),2,high,ports,network);for(unsigned cap=4;cap<=len+1;++cap){Bytes out(cap+4,0x5a);C(sm8750usb::configDescriptor(out.data(),cap,2,high,ports,network)==len);C(std::equal(out.begin(),out.begin()+std::min(cap,len),ref.begin()));C(out[cap]==0x5a);}}
  break;
 case 210: // NTB parameters declared little-endian; independent byte layout for differing capacities.
  for(uint32_t in:{2048u,4096u,8192u,16384u,65532u})for(uint32_t out:{2048u,4608u,8192u,16384u,65532u}){Bytes p(29,0xa5),ref={28,0,1,0};for(unsigned k=0;k<4;++k)ref.push_back(uint8_t(in>>(8*k)));ref.insert(ref.end(),{4,0,0,0,4,0,0,0});for(unsigned k=0;k<4;++k)ref.push_back(uint8_t(out>>(8*k)));ref.insert(ref.end(),{4,0,0,0,4,0,0,0});C(n::ntbParameters(p.data(),in,out)==28);C(std::equal(ref.begin(),ref.end(),p.begin())&&p[28]==0xa5);}
  break;
 }
}
int main(int argc,char**argv){if(argc!=2)return 1;unsigned id=unsigned(std::strtoul(argv[1],nullptr,10));if(id>=191&&id<=200)wifi(id);else if(id<=210&&id>=201)usb(id);else return 1;std::printf("{\"checks\":%u,\"mismatches\":%u}\n",checks,mismatches);return mismatches?2:0;}
