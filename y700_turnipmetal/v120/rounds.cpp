// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Each invocation selects ONE named scenario. Independent reference sets and expected wire output.
#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <vector>
#include "StagedSet.h"
#include "FcDesktop.h"
#include "vt/Sm8750VideoVTEncoder.h"
static int checks=0,failures=0;
#define V(e) do{++checks;if(!(e)){++failures;std::fprintf(stderr,"diff line %d: %s\n",__LINE__,#e);}}while(0)
static void residency(unsigned shape,unsigned op){
    StagedSet<unsigned> s; std::set<unsigned> w,c,hardware;
    auto verify=[&](){std::set<unsigned> view;s.forEachCommitted([&](unsigned x){V(view.insert(x).second);});
      V(view==c);V(std::set<unsigned>(s.wanted().begin(),s.wanted().end())==w);V(hardware==c);};
    auto add=[&](unsigned x){s.add(x);w.insert(x);verify();};
    auto del=[&](unsigned x){s.remove(x);w.erase(x);verify();};
    auto all=[&]{s.removeAll();w.clear();verify();};
    auto commit=[&]{unsigned notifications=0;
      std::vector<unsigned> diff;std::set_symmetric_difference(w.begin(),w.end(),c.begin(),c.end(),std::back_inserter(diff));
      s.commit([&](unsigned a){++notifications;V(hardware.insert(a).second);},[&](unsigned a){++notifications;V(hardware.erase(a)==1);});
      V(notifications==diff.size());c=w;verify();};
    switch(shape){case 0:break;case 1:add(1);break;case 2:add(1);commit();break;
    case 3:add(1);commit();del(1);break;case 4:add(1);add(2);commit();del(1);add(3);break;
    case 5:for(auto x:{1u,2u,3u})add(x);commit();all();break;
    case 6:for(unsigned x=0;x<128;x++)add(x);commit();break;
    case 7:add(3);commit();del(3);add(3);add(17);break;default:std::abort();}
    switch(op){case 0:commit();commit();break;case 1:add(1);add(1);commit();break;case 2:del(1);del(1);commit();break;
    case 3:del(1);add(1);commit();break;case 4:add(2);del(2);commit();break;case 5:all();add(1);commit();break;
    case 6:add(18);commit();del(18);add(19);commit();break;case 7:all();commit();add(3);commit();all();commit();break;default:std::abort();}
}
static void gop(unsigned shape,unsigned op){
    using namespace sm8750video::vtenc;
    struct Profile{unsigned fps,w,h;bool hevc;unsigned depth,rc;};
    const Profile profile[]={{24,1920,1080,false,8,0},{30,1080,1920,false,8,1},{50,2560,1440,true,8,2},
                             {60,3840,2160,true,10,1},{90,1904,3040,true,8,0},{120,1280,720,false,8,2}};
    const Profile p=profile[shape];EncSettings s;s.configureCodec(p.hevc);s.width=p.w;s.height=p.h;s.bitDepth=p.depth;
    auto set=[&](const char*key,int n,char type){vtwire::Plist plist;uint8_t b[256];PlistView v;
      int ix= type=='s'?plist.realBits(std::bit_cast<uint64_t>(double(n)/1000.0)):type=='b'?plist.boolean(n!=0):plist.integer(n);
      auto size=plist.write(ix,b,sizeof b);V(v.parse(b,size));return s.applyProperty(key,v,v.topObject);};
    V(set("ExpectedFrameRate",p.fps,'i')==0);
    if(p.rc==1)V(set("ConstantBitRate",3000000,'i')==0);
    if(p.rc==2){uint8_t b[256];PlistView v;vtwire::Plist plist;auto n=plist.write(plist.realBits(std::bit_cast<uint64_t>(0.75)),b,sizeof b);V(v.parse(b,n));V(s.applyProperty("Quality",v,v.topObject)==0);}
    auto f=[&](unsigned a){V(set("MaxKeyFrameInterval",a,'i')==0);};
    auto t=[&](unsigned a){V(set("MaxKeyFrameIntervalDuration",a,'s')==0);};
    auto chk=[&](unsigned expected){const auto r=s.toHfiParams();V(r.gopFrames==expected);V(r.fps==p.fps);
      V(r.hevc==p.hevc);V(r.width==p.w&&r.height==p.h);V(r.bitDepth==p.depth);V(r.rateControl==p.rc);};
    switch(op){
    case 0:chk(2*p.fps-1);break;
    case 1:f(57);chk(56);break;
    case 2:t(500);chk((p.fps+1)/2-1);break;
    case 3:f(360);t(500);chk((p.fps+1)/2-1);break;
    case 4:t(500);f(360);chk((p.fps+1)/2-1);break;
    case 5:t(2000);f(7);chk(6);break;
    case 6:f(120);t(1);chk(0);break;
    case 7:f(7);t(1000);f(0);chk(p.fps-1);break;
    case 8:f(360);t(500);t(0);chk(359);break;
    case 9:t(60000);chk(599);break;
    default:std::abort();}
}
static void desktop(unsigned profile,unsigned op){
    using namespace y700v120; Catalog c{};c.count=3;c.generation=27;c.activeId=1000;
    const Size native[]={{1920,1080},{2560,1440},{3840,2160},{1280,720},{640,480}};
    const auto n=native[profile];auto timing=[](unsigned id,Size s,unsigned hz){Timing t{};t.id=id;t.width=s.w;t.height=s.h;t.refreshHz=hz;return t;};
    c.items[0]=timing(1000,n,60);c.items[1]=timing(1001,n,30);c.items[2]=timing(1002,profile==4?Size{800,600}:Size{640,480},60);
    auto sel=[&](uint32_t gen,uint32_t id,bool ready){return select(c,gen,id,1000,ready);};
    switch(op){case 0:{auto r=sel(27,1000,false);V(r.physical==&c.items[0]&&!r.scaled&&r.desktop==n);break;}
    case 1:V(!sel(27,Double|1000,false).physical);break;
    case 2:{auto r=sel(27,Double|1001,true); if(profile==2)V(!r.physical);else {V(r.physical==&c.items[1]&&r.physical->refreshHz==30&&r.scaled);V((r.desktop==Size{2*n.w-1,2*n.h}));}break;}
    case 3:V(!sel(27,Double|1002,true).physical);break;
    case 4:V(!sel(26,1000,true).physical);V(!sel(0,Double|1000,true).physical);break;
    case 5:V(!sel(27,1006,true).physical&&!sel(27,1000|(1u<<19),true).physical);
      V(!select(c,27,1000,999,true).physical);c.activeId=0;V(!sel(27,1000,false).physical);
      c.activeId=1000;c.items[1].id=1000;V(!sel(27,1000,true).physical);break;
    case 6:{auto a=sourceLimit(c,27,1000,true),b=sourceLimit(c,27,1000,false);
      V((a==(profile==2?Size{6400,3600}:Size{2*n.w-1,2*n.h})));V(b==n);break;}
    case 7:{auto old=c;c.count=0;V(!sel(27,1000,true).physical);c=old;++c.generation;V(!sel(27,1000,true).physical);V(sel(28,1000,true).physical==&c.items[0]);break;}
    case 8:c.count=17;V(!sel(27,1000,true).physical);c.count=3;c.items[0].width=1;V(!sel(27,1000,true).physical);break;
    default:std::abort();}
}
int main(int argc,char**argv){if(argc!=4)return 2;unsigned a=unsigned(std::atoi(argv[2])),b=unsigned(std::atoi(argv[3]));
if(!std::strcmp(argv[1],"residency")&&a<8&&b<8)residency(a,b);
else if(!std::strcmp(argv[1],"gop")&&a<6&&b<10)gop(a,b);
else if(!std::strcmp(argv[1],"desktop")&&a<5&&b<9)desktop(a,b);
else return 2;
std::printf("%d checks %d differences\n",checks,failures);return failures?1:0;}
