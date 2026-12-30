// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Generated FC Wi-Fi telemetry and ordinary scan metadata only; synthetic data.
#include "WifiHtVht.h"
#include "WifiDot11.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <vector>
using namespace sm8750wifi;
static unsigned checks, mismatches;
#define TEST(x) do { ++checks; if (!(x)) { if(mismatches<4) std::fprintf(stderr,"comparison failed line %d\n",__LINE__); ++mismatches; }} while(false)
using Byte=uint8_t;
using Bytes=std::vector<Byte>;
static void ie(Bytes &b, Byte tag, const Bytes &p){b.push_back(tag); b.push_back(Byte(p.size()));b.insert(b.end(),p.begin(),p.end());}
static Bytes beacon(Byte id, const Bytes &ssid={65}, bool probe=false){
 Bytes b(36);b[0]=probe?0x50:0x80;b[16]=2;b[21]=id;b[32]=100;
 ie(b,0,ssid);ie(b,3,{36});return b;
}
static ScanEntry* add(ScanList &list,Byte id,int rssi,const Bytes &ssid={65},bool probe=false,uint32_t tuned=5180){
 Bytes b=beacon(id,ssid,probe);WmiMgmtRx rx{};rx.frame=b.data();rx.bytes=uint32_t(b.size());rx.signalDbm=rssi;rx.freq=tuned;return scanAdd(list,rx);
}
static ScanEntry* find(ScanList &list,Byte id){
 for(unsigned i=0;i<list.count;i++)if(list.entries[i].bssid[5]==id)return &list.entries[i];
 return nullptr;
}
// 51: a legacy rate is the maximum of the values, not the position on the wire.
// 802.11 Supported Rates + Extended Supported Rates retain their received order.
static void r51(){
 std::array<Byte,4>a={0x98,0xb0,0x0c,108};std::sort(a.begin(),a.end());
 do {
  Bytes b=beacon(1);ie(b,1,{a[0],a[1],a[2]});ie(b,50,{a[3]}); ScanEntry net{};bool probe=false;
  TEST(wmiParseBeacon(net,b.data(),uint32_t(b.size()),probe));
  TEST(net.rateCount==4 && std::equal(net.rates,net.rates+4,a.begin()));
  TEST(phyMetrics(PhyChoice{},net).rateMbps==54u);
 }while(std::next_permutation(a.begin(),a.end()));
 // A membership selector (127) is not a 63.5 Mbps data rate. On 2.4GHz
 // a CCK-only BSS can legitimately have a ceiling below the 6 Mbps default.
 for(auto pair:{std::pair<Bytes,unsigned>{{108,127},54},{{22,2},11},{{2},1},{{11},5},{{127},6},{{},6}}){
  ScanEntry net{};PhyChoice c{};c.phyMode=kWmiModeLegacy24;
  net.rateCount=uint8_t(pair.first.size());std::copy(pair.first.begin(),pair.first.end(),net.rates);
  TEST(phyMetrics(c,net).rateMbps==pair.second);
 }
 // Confirm that the reported ceiling uses the same ordinary rate vocabulary
 // as the existing association offer routine, on each valid band.
 const std::array<Byte,8> ofdm={12,18,24,36,48,72,96,108};
 const std::array<Byte,4> cck={2,4,11,22};
 for(bool band5:{false,true})for(unsigned code=0;code<256;code+=17)for(bool member:{false,true}){
  ScanEntry net{};PhyChoice c=phyChoose(net,kPhyLegacy,1,band5,band5?5180:2412);
  for(unsigned k=0;k<ofdm.size();k++)if(code&(1u<<k))
   net.rates[net.rateCount++]=Byte(ofdm[k]|((k%2)?0x80:0));
  if(!band5)for(unsigned k=0;k<cck.size();k++)net.rates[net.rateCount++]=Byte(cck[k]|((k%2)?0x80:0));
  if(member)net.rates[net.rateCount++]=127;
  Byte offered[16]={};auto n=dot11OfferRates(net,band5,offered,sizeof offered);
  unsigned ceiling=0;for(unsigned k=0;k<n;k++)ceiling=std::max(ceiling,unsigned(offered[k]&0x7f)/2u);
  // No announced data rate: the reporting API already uses 6Mbps fallback,
  // rather than guessing a maximum from the mandatory association offer set.
  if(band5&&!code)ceiling=6;
  TEST(phyMetrics(c,net).rateMbps==ceiling);
 }
}
// 52: maps >=80 vs 160MHz wide NSS are distinct; asymmetric receiver/transmit caps.
// Reference integer carrier/symbol-time arithmetic rather than using ofdmRateMbps.
static void r52(){
 for(unsigned width:{20u,40u,80u,160u}) for(unsigned nss:{1u,2u}) for(unsigned rx=0;rx<3;rx++)for(unsigned tx=0;tx<3;tx++){
  PhyChoice c{};c.kind=kPhyHe;c.nss=nss;c.bw40=width>=40;c.bw80=width>=80;c.bw160=width==160;c.wideNss=1;
  const unsigned n=width==160?1:nss;
  c.peerHe.rx[width==160?1:0]=uint16_t(n==2?0xfff0|(rx*5):0xfffc|rx);
  c.peerHe.tx[width==160?1:0]=uint16_t(n==2?0xfff0|(tx*5):0xfffc|tx);
  unsigned mcs=7+2*std::min(rx,tx);
  // MCS7=5, 9=20/3, 11=25/3 data bits per tone.
  unsigned tones=width==20?234:width==40?468:width==80?980:1960;
  unsigned rateTimes3=mcs==7?15:mcs==9?20:25;
  unsigned reference=(tones*rateTimes3*n*10+204)/(3*136);
  auto m=phyMetrics(c,ScanEntry{});
  TEST(m.bandwidthMhz==width && m.nss==n && m.mcs==mcs && m.guardIntervalNs==800 && m.rateMbps==reference);
 }
}
// 53: HE firmware stream masks stop at the first missing stream even if a higher
// stream is advertised as supported; independently rebuild contiguous prefix.
static void r53(){
 for(unsigned m=0;m<65536;m+=17) for(unsigned chains=0;chains<=8;chains++){
  uint16_t expected=0xffff;
  for(unsigned s=0;s<chains;s++){
   unsigned code=(m>>(s*2))%4;if(code==3)break;
   expected=uint16_t(expected-((3-code)<<(2*s)));
  }
  TEST(wmiHeMcs(uint16_t(m),chains)==expected);
 }
}
// 54: both specified encodings of contiguous 160MHz map the four primary
// channels in each constituent 80MHz block to its center.
static void r54(){
 for(unsigned wide:{5250u,5570u})for(int off:{-70,-50,-30,-10,10,30,50,70}){
  unsigned f=unsigned(int(wide)+off),primary=unsigned(int(wide)+(off<0?-40:40));
  Byte legacy[3]={2,Byte((wide-5000)/5),0};
  Byte modern[3]={1,Byte((primary-5000)/5),Byte((wide-5000)/5)};
  auto l=heCenters(f,legacy),m=heCenters(f,modern);
  TEST(l.wide==wide && l.primary80==primary);
  TEST(m.wide==wide && m.primary80==primary);
 }
 // Ordinary 80MHz center geometry: only four 20MHz centers are constituents.
 for(unsigned center:{5210u,5290u,5530u,5610u,5690u,5775u}) for(int off=-50;off<=50;off+=5){
  Byte op[3]={1,Byte((center-5000)/5),0};auto r=heCenters(unsigned(int(center)+off),op);
  bool belongs=off==10||off==-10||off==30||off==-30;
  TEST(r.primary80==(belongs?center:0) && r.wide==0);
 }
}
// 55: VHT derives only implemented capabilities and canonicalizes MPDU=3 and
// receive STBC from arbitrary firmware flags, never exposing unsupported TXBF.
static void r55(){
 unsigned kept=kDot11VhtCapMaxMpduMask|kDot11VhtCapRxLdpc|kDot11VhtCapSgi80|kDot11VhtCapAmpduMask;
 uint32_t raw=0x12345678;
 for(unsigned i=0;i<4096;i++){
  raw=raw*1664525u+1013904223u;if(!raw)raw=1;
  unsigned m=raw&kept;if((m&3)==3)m=(m&~3u)|kDot11VhtCapMaxMpdu11454;
  if(raw&kDot11VhtCapRxStbcMask)m|=kDot11VhtCapRxStbc1;
  TEST(ownVhtCapFromFw(raw)==m);
 }
 TEST(ownVhtCapFromFw(0)==kOwnVhtCap);
}
// 56: even a long sequence of empty completed scans keeps the prior observations.
static void r56(){
 ScanListWith<4> l;scanRoundBegin(l);add(l,1,-32);add(l,2,-80);
 for(unsigned i=0;i<128;i++){
  scanRoundBegin(l);TEST(l.roundFrames==0);TEST(scanExpire(l,2,nullptr,nullptr)==0 && l.count==2);
 }
 scanRoundBegin(l);add(l,3,-50);
 TEST(scanExpire(l,2,nullptr,nullptr)==2 && l.count==1 && l.entries[0].bssid[5]==3);
}
// 57: joined network is protected even if it is explicitly suspect, whereas
// a missed suspect is dropped one full round earlier than other entries.
static void r57(){
 for(unsigned k:{2u,3u,4u,5u})for(unsigned joined:{1u,2u,3u})for(unsigned suspect:{1u,2u,3u}){
  ScanListWith<4> l;scanRoundBegin(l);for(Byte id:{1,2,3})add(l,id,-50);
  std::array<Byte,6> j={2,0,0,0,0,Byte(joined)},s={2,0,0,0,0,Byte(suspect)};
  for(unsigned age=1;age<=k;age++){
   scanRoundBegin(l);add(l,4,-55);unsigned expected=0;
   for(unsigned id=1;id<=3;id++)expected+=id==joined ||(age<k && id!=suspect);
   scanExpire(l,k,s.data(),j.data());
   TEST(l.count==expected+1 && find(l,Byte(joined)) && find(l,4));
   TEST(bool(find(l,Byte(suspect)))==(joined==suspect));
  }
 }
}
// 58: capacity eviction prioritizes the oldest non-associated entry; among
// entries from the current round, a weaker newcomer is dropped, not evicted.
static void r58(){
 for(bool keep:{false,true}) for(unsigned old:{0u,1u,2u}) for(int strength:{-100,-80,-40,-10}){
  ScanListWith<2> l;scanRoundBegin(l);add(l,1,-60);add(l,2,-40);
  l.keepSet=keep;l.keepBssid[0]=2;l.keepBssid[5]=1;
  if(old){scanRoundBegin(l);if(old==1)add(l,1,-60);else add(l,2,-40);}
  Byte victim=0;int victimRSSI=0;
  if(keep){victim=2;victimRSSI=-40;}
  else if(old==1){victim=2;victimRSSI=-40;}
  else {victim=1;victimRSSI=-60;}
  bool stale=(old==1 && victim==2)||(old==2 && victim==1);
  bool expectedAccept=stale || strength>victimRSSI;
  auto p=add(l,3,strength);
  TEST(bool(p)==expectedAccept && l.count==2 && l.evicted==unsigned(expectedAccept) && l.dropped==unsigned(!expectedAccept));
  TEST(bool(find(l,victim))==!expectedAccept);
  if(keep)TEST(find(l,1)!=nullptr);
 }
}
// 59: HE PPE IE serialization checks little-endian mask bytes, layout at 80/160,
// and the size contract for legal PPE lengths using independent byte positions.
static void r59(){
 for(bool wide:{false,true})for(unsigned last=0;last<4;last++)for(unsigned ru=1;ru<=15;ru++){
  HeCaps c{};c.seen=true;c.phy[0]=kHePhyCap0Bw80|(wide?kHePhyCap0Bw160:0);c.ppeBytes=Byte(hePpeBytes(Byte(last|ru<<3)));c.phy[6]|=0x80;
  c.ppe[0]=Byte(last|ru<<3);
  for(unsigned i=1;i<c.ppeBytes;i++)c.ppe[i]=Byte(i*17+3);
  for(unsigned i=0;i<6;i++)c.mac[i]=Byte(i+1);
  c.rx[0]=0xfffa;c.tx[0]=0xfff5;c.rx[1]=0xfffc;c.tx[1]=0xfffd;
  unsigned base=wide?26:22; unsigned ruCount=0;for(unsigned j=0;j<4;j++)ruCount+=(ru>>j)&1;
  unsigned length=base+(7+6*(last+1)*ruCount+7)/8;
  std::vector<Byte> p(length+1,0xa5);TEST(heIeSize(c)==length);heWriteCap(p.data(),c);
  TEST(p[0]==35 && p[18]==0xfa && p[19]==0xff && p[20]==0xf5 && p[21]==0xff);
  TEST(std::equal(c.ppe,c.ppe+c.ppeBytes,p.data()+base) && p[length]==0xa5);
  HeCaps reread{};TEST(heParseCap(reread,p.data(),length)&&reread.seen&&reread.rx[0]==c.rx[0]&&reread.tx[0]==c.tx[0]&&reread.ppeBytes==c.ppeBytes);
 }
}
// 60: synthetic same-BSSID hidden observation/probe preserves the revealed
// display name; renaming a visible BSS wholesale resets old beacon metadata.
static void r60(){
 for(unsigned n=1;n<=32;n++)for(bool zero:{false,true}){
  ScanListWith<2> l;scanRoundBegin(l);Bytes hid(zero?n:0),sss(n,65),ren(n,66);
  add(l,1,-70,hid);auto* p=add(l,1,-60,sss,true);
  TEST(p && !p->hidden && p->ssidLength==n && p->ssid[0]=='A');
  p=add(l,1,-75,hid);
  TEST(p && !p->hidden && p->ssidLength==n && p->ssid[0]=='A' && p->rssi==-60);
  p=add(l,1,-82,ren,true);
  TEST(p && p->ssid[0]=='B' && p->ssidLength==n && p->beacons==0 && p->probes==1 && p->rssi==-82 && l.count==1);
 }
}
int main(int argc,char**argv){
 if(argc!=2)return 64;
 switch(std::atoi(argv[1])){case 51:r51();break;case 52:r52();break;case 53:r53();break;case 54:r54();break;case 55:r55();break;case 56:r56();break;case 57:r57();break;case 58:r58();break;case 59:r59();break;case 60:r60();break;default:return 64;}
 std::printf("{\"checks\":%u,\"mismatches\":%u}\n",checks,mismatches);return mismatches?2:0;
}
