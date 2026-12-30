// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Pure host behavioral replay of FC's real input, sensor, battery telemetry
// and decoder state/geometry. No hardware/target calls.
#include <algorithm>
#include <array>
#include <atomic>
#include <barrier>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>
#include <string>
#include "SensorsFixed.h"
#include "SensorsOrient.h"
#include "SensorsPolicy.h"
#include "TouchRotation.h"
#include "TouchScreenHid.h"
#include "StylusHid.h"
#include "CoverAttach.h"
#include "PogoContacts.h"
#include "PowerKey.h"
#include "PowerValues.h"
#include "VideoGeometry.h"
#include "VideoStreamState.h"
#include "y700-macos/drivers/board/erhai/keyboard/HidReports.h"

static unsigned checks=0, failures=0;
static bool retreat=false;
#define CHECK(c) do { ++checks; if(!(c)) { if(failures<8) std::printf("mismatch line=%d\n",__LINE__); ++failures; }} while(0)
static void r91(){
    // An observed candidate must endure 250ms within an uninterrupted time base.
    for(int axis=0;axis<3;++axis) for(int sign:{-1,1}) for(uint64_t newbase:{0ull,25ull,900ull}){
        int32_t v[3]={}; v[axis]=sign*65536;
        SnoState s; sno_init(&s);
        if(!retreat){
            uint64_t start=(1ull<<32)-newbase-100;
            CHECK(sno_update(&s,v[0],v[1],v[2],start)==-1);
            CHECK(sno_update(&s,v[0],v[1],v[2],start+249)==-1);
            int expected=axis==0?(sign<0?SNO_LANDSCAPE_LEFT:SNO_LANDSCAPE_RIGHT):
                         axis==1?(sign<0?SNO_PORTRAIT:SNO_UPSIDE_DOWN):
                                 (sign<0?SNO_FACE_UP:SNO_FACE_DOWN);
            CHECK(sno_update(&s,v[0],v[1],v[2],start+250)==expected);
            continue;
        }
        CHECK(sno_update(&s,v[0],v[1],v[2],1000)==-1);
        CHECK(sno_update(&s,v[0],v[1],v[2],newbase)==-1);
        CHECK(sno_update(&s,v[0],v[1],v[2],newbase+249)==-1);
        int expected=axis==0?(sign<0?SNO_LANDSCAPE_LEFT:SNO_LANDSCAPE_RIGHT):
                     axis==1?(sign<0?SNO_PORTRAIT:SNO_UPSIDE_DOWN):
                             (sign<0?SNO_FACE_UP:SNO_FACE_DOWN);
        CHECK(sno_update(&s,v[0],v[1],v[2],newbase+250)==expected);
    }
}
static void r92(){
    // Independent downstream rotation settling must not treat regression as elapsed.
    PsRotationConfig c;ps_rotation_defaults(&c);
    for(int edge=0;edge<4;++edge)for(uint64_t base:{0ull,99ull,700ull}){
        PsRotation r;ps_rotation_init(&r);
        if(!retreat){
            uint64_t start=(1ull<<32)-base-100;
            CHECK(ps_rotation_step(&r,&c,edge,false,false,start)==-1);
            CHECK(ps_rotation_step(&r,&c,edge,false,false,start+c.settle_ms-1)==-1);
            CHECK(ps_rotation_step(&r,&c,edge,false,false,start+c.settle_ms)==edge*90);
            // A second orientation settles before the minimum publication interval.
            int next=(edge+1)%4;uint64_t at=start+c.settle_ms;
            CHECK(ps_rotation_step(&r,&c,next,false,false,at+1)==-1);
            CHECK(ps_rotation_step(&r,&c,next,false,false,at+c.min_interval_ms-1)==-1);
            CHECK(ps_rotation_step(&r,&c,next,false,false,at+c.min_interval_ms)==next*90);
            continue;
        }
        CHECK(ps_rotation_step(&r,&c,edge,false,false,1000)==-1);
        CHECK(ps_rotation_step(&r,&c,edge,false,false,base)==-1);
        CHECK(ps_rotation_step(&r,&c,edge,false,false,base+c.settle_ms-1)==-1);
        CHECK(ps_rotation_step(&r,&c,edge,false,false,base+c.settle_ms)==edge*90);
    }
}
static void r93(){
    // Build midpoint ratios whose exact numerator ends halfway between two
    // IEEE-754 representable numbers. Ties choose the even significand.
    for(uint64_t d:{1ull,2ull,16ull,1024ull,65536ull,1048576ull}){
        for(uint32_t k=0;k<8192;++k){
            uint64_t lo=(1u<<24)+2u*k, mid=lo+1;
            uint64_t want=(k&1)?lo+2:lo;
            auto b=std::bit_cast<uint32_t>(float(want/double(d)));
            CHECK(sfx_float_from_ratio(mid,d)==b);
        }
    }
}
static void r94(){
    // Pressure: float(hPa)*2^16/10, half away from zero. Target exact and
    // adjacent half-ties specifically, unlike the historical +/-1 random audit.
    for(int n=-120000;n<=120000;n+=10){
        float mid=std::ldexp(float(n+5),-16);
        for(float f:{std::nextafter(mid,-INFINITY),mid,std::nextafter(mid,INFINITY)}){
            long double v=std::ldexp((long double)f,16)/10;
            int32_t exp=int32_t(v<0?std::ceil(v-0.5L):std::floor(v+0.5L));
            CHECK(sfx_pressure_kpa(std::bit_cast<uint32_t>(f))==exp);
        }
    }
    // Additional physically plausible pressure range, 300..1100 hPa,
    // straddling each 1/8 hPa value at its adjacent IEEE-754 values.
    for(int i=2400;i<=8800;++i){
        float mid=float(i)/8;
        for(float f:{std::nextafter(mid,-INFINITY),mid,std::nextafter(mid,INFINITY)}){
            long double v=std::ldexp((long double)f,16)/10;
            CHECK(sfx_pressure_kpa(std::bit_cast<uint32_t>(f))==int32_t(std::floor(v+0.5L)));
        }
    }
}
static void r95(){
    // Inverse of every signed axis permutation; no lost component or stale map.
    std::array<uint8_t,3> p{0,1,2};
    do{
        for(unsigned mask=0;mask<8;++mask){
            SfxAxes a{},inv{};
            for(unsigned j=0;j<3;++j){a.src[j]=p[j];a.neg[j]=(mask>>j)&1;inv.src[p[j]]=j;inv.neg[p[j]]=a.neg[j];}
            CHECK(sfx_axes_valid(&a)&&sfx_axes_valid(&inv));
            for(int32_t k=-97;k<98;++k){
                int32_t x[3]={k,3*k+11,17-k*7}, y[3],z[3];
                sfx_axes_apply(&a,x,y);sfx_axes_apply(&inv,y,z);
                CHECK(std::equal(x,x+3,z));
            }
        }
    }while(std::next_permutation(p.begin(),p.end()));
}
static void r96(){
    using namespace erhaitouch;
    // Independent normalized integer mapping and monotonic endpoints across
    // different native/rotated coordinate ranges including a one-point axis.
    for(int sz:{1,2,3,4,1080,1904,3040,24000,33920}){
        unsigned last=0;
        for(int x=-2;x<=sz+2;++x){
            unsigned want=sz==1?0:unsigned(uint64_t(std::clamp(x,0,sz-1))*32767u/unsigned(sz-1));
            unsigned got=screenScale(x,sz);CHECK(got==want);CHECK(got>=last);last=got;
        }
    }
}
static void r97(){
    // Independently parse HID short items: count bits by report ID and direction,
    // ensure modifiers and consumer declarations have distinct report IDs.
    unsigned id=0,bits=0,count=0,depth=0,groups=0;
    unsigned in[256]{},out[256]{},groupPage=0,page=0;
    auto &d=erhaikbd::kKeyboardDescriptor;
    for(size_t i=0;i<sizeof d;){
        unsigned prefix=d[i++],n=prefix&3; if(n==3)n=4;
        if(i+n>sizeof d){CHECK(false);break;}
        unsigned value=0;for(unsigned j=0;j<n;++j)value|=unsigned(d[i++])<<(j*8);
        switch(prefix&0xfc){
            case 0x04:page=value;break;
            case 0x74:bits=value;break;
            case 0x94:count=value;break;
            case 0x84:id=value;break;
            case 0xa0:++depth;++groups;groupPage=page;break;
            case 0xc0:CHECK(depth==1);--depth;break;
            case 0x80:CHECK(depth==1);in[id]+=bits*count;if(id==6)CHECK(groupPage==0x0c&&page==0x0c&&bits==16&&count==2);break;
            case 0x90:CHECK(depth==1&&id==5&&page==0x08);out[id]+=bits*count;break;
        }
    }
    CHECK(groups==2&&depth==0);CHECK(in[5]==64);CHECK(out[5]==8);CHECK(in[6]==32);CHECK(out[6]==0);
    for(unsigned i=0;i<256;++i)if(i!=5&&i!=6)CHECK(!in[i]&&!out[i]);
}
static void r98(){
    using erhaiwire::AttachSense;
    // Failed attach stays blocked during the entire low-run. A complete
    // detached evidence run re-arms normal cadence and six-sample attachment.
    for(unsigned high=0;high<=24;++high)for(unsigned low=0;low<=23;++low){
        AttachSense s;s.failed();
        for(unsigned i=0;i<30;++i)CHECK(s.sample(true)==AttachSense::none);
        for(unsigned i=0;i<high;++i){auto e=s.sample(false);CHECK(e==(i>=19?AttachSense::detach:AttachSense::none));}
        CHECK(s.periodMs()==(high>=20?20u:50u));
        for(unsigned i=0;i<low;++i){
            auto e=s.sample(true);CHECK(e==(high>=20&&i>=5?AttachSense::attach:AttachSense::none));
        }
    }
}
static void r99(){
    // Interleave two contact slots with repeated down/up transitions in a single
    // ordinary cover report. Independent transition mask model creates output
    // boundaries and verifies that a slot never loses a release or coordinates.
    using erhaiwire::Contacts;
    for(unsigned code=0;code<1024;++code){
        Contacts got{};std::array<bool,2> down{};std::array<unsigned,2> lastX{},lastY{};
        unsigned changed=0;std::vector<std::array<unsigned,6>> expected,actual;
        uint8_t b[27]{};unsigned v=code;
        auto record=[&]{expected.push_back({unsigned(down[0]),unsigned(down[1]),lastX[0],lastX[1],lastY[0],lastY[1]});};
        for(unsigned j=0;j<5;++j){
            unsigned slot=v&1, next=(v>>1)&1;v>>=2;unsigned x=100+j*37,y=300+j*53;
            b[j*5]=uint8_t((slot<<4)|(next?3:0));b[j*5+1]=uint8_t(x);b[j*5+2]=uint8_t(x>>8);
            b[j*5+3]=uint8_t(y);b[j*5+4]=uint8_t(y>>8);
            if(down[slot]!=bool(next)){
                if(changed&(1u<<slot)){record();changed=0;}
                changed|=1u<<slot;
            }
            if(next){lastX[slot]=x;lastY[slot]=y;}
            down[slot]=next;
        }
        b[25]=5;b[26]=0;record();
        CHECK(got.update(b,sizeof b,[&](const Contacts &c){
            actual.push_back({unsigned(c.slots[0].down()),unsigned(c.slots[1].down()),c.slots[0].x,c.slots[1].x,c.slots[0].y,c.slots[1].y});
        }));
        CHECK(actual==expected);
    }
}
static void r100(){
    // Model physical toggle persistence across arbitrary repeated wake and
    // disconnect events, preserving prior selection on an unknown status.
    for(unsigned code=0;code<4096;++code){
        erhaiwire::TouchpadPolicy p;bool disabled=false;unsigned v=code;
        for(unsigned j=0;j<6;++j){
            unsigned op=v&3;v>>=2;
            if(op==0){p.onDisconnect();disabled=false;}
            if(op==1){p.onUserToggle(0);disabled=false;}
            if(op==2){p.onUserToggle(1);disabled=true;}
            if(op==3)p.onUserToggle(-1);
            for(bool awake:{false,true})for(bool sent:{false,true})
                CHECK(p.shouldAutoEnable(awake,sent)==(awake&&!sent&&!disabled));
        }
    }
}
static void r101(){
    using namespace erhaitouch::stylus;
    // Verify wire endianness and out-of-range-axis normalization when the
    // caller packs normal pen samples near pressure and tilt bounds.
    for(unsigned f=0;f<32;++f)for(int32_t pressure:{-1,0,1,127,16383,16384,16385})
      for(int32_t tilt:{-89,-60,-1,0,1,60,89}){
        PenSample s{{3333,2222},{uint8_t(f),pressure,tilt,-tilt}}, d{};
        uint8_t bytes[11]{};bytes[10]=0xce;
        CHECK(packPenReport(s,0,bytes,sizeof bytes));CHECK(bytes[10]==0xce&&bytes[0]==1);
        CHECK(bytes[2]==5&&bytes[3]==13&&bytes[4]==174&&bytes[5]==8);
        const bool range=f&16;int p=range&&(f&5)?std::clamp(pressure,0,16384):0;
        CHECK((bytes[6]|unsigned(bytes[7])<<8)==unsigned(p));
        CHECK(bytes[1]==(range?f:0));
        CHECK(int8_t(bytes[8])==(range?std::clamp(tilt,-60,60):0));
        CHECK(int8_t(bytes[9])==(range?std::clamp(-tilt,-60,60):0));
        CHECK(decodePenReport(bytes,10,d));
    }
}
static void r102(){
    using namespace erhaitouch::stylus;
    // Coordinate transform from landscape sensor to each logical orientation.
    // Independent normalized matrix working in [0,1], rounded to HID integer.
    for(int x:{0,1,12000,23998,23999})for(int y:{0,1,16960,33918,33919})
      for(unsigned a:{0u,90u,180u,270u}){
        PenSample in{{x,y},{uint8_t(kInRange|kTip),1,23,-31}}, p=mapSensorPen(in,a);
        long double u=(long double)y/33919,v=1-(long double)x/23999;
        int tx=-31,ty=-23;
        for(unsigned i=0;i<a/90;++i){long double tmp=u;u=1-v;v=tmp;int t=tx;tx=-ty;ty=t;}
        CHECK(p.point.x==std::lround(u*33919)&&p.point.y==std::lround(v*23999));
        CHECK(p.axes.tiltX==tx&&p.axes.tiltY==ty);
    }
}
static void r103(){
    // Writer thread only owns requested; frame thread alone owns shown and
    // changes. Barriers give an unambiguous inter-thread delivery schedule.
    PatRotation r;pat_init(&r);std::barrier sync(2);
    const unsigned angles[]={90,180,270,0,270,90};
    std::thread writer([&]{for(unsigned i=0;i<600;++i){
        (void)pat_request(&r,angles[i%6]);sync.arrive_and_wait();sync.arrive_and_wait();
    }});
    unsigned shown=0,changes=0;
    for(unsigned i=0;i<600;++i){
        sync.arrive_and_wait();
        CHECK(pat_latch(&r,0)==shown);
        if(i%3==2){unsigned want=angles[i%6];changes+=(shown!=want);shown=want;}
        CHECK(pat_latch(&r,i%3==2)==shown&&r.changes==changes);
        sync.arrive_and_wait();
    }
    writer.join();
}
static void r104(){
    using namespace erhaibuttons;
    // A wake-reset midpress drops the report and does not leave deferred
    // completion pending, irrespective of whether key was pass-through/held/long.
    for(bool hold:{false,true})for(uint64_t wait:{0ull,50ull,1500ull})for(unsigned mask=0;mask<8;++mask){
        PowerKey p;uint32_t duration=0xabc;
        CHECK(p.update(true,hold,1000,&duration)==PowerStep::none);
        CHECK(p.update(true,hold,1000+wait,&duration)==PowerStep::none);
        auto before=p.shortPresses();p.reset();
        CHECK(!p.reported()&&!p.holding()&&!p.starts(false));
        CHECK(p.report(7,uint8_t(mask))==(mask&~kKeyPower));
        CHECK(p.update(false,hold,1000+wait+1,&duration)==PowerStep::none);
        CHECK(p.shortPresses()==before&&duration==0xabc);
        CHECK(p.update(true,false,20000,&duration)==PowerStep::none&&p.reported());
    }
}
static void r105(){
    using namespace erhaipower;
    // Time-to-full/empty display values in minutes, no changes to charging.
    // Test signed measurement unavailable, half-minute rounding and sentinel
    // separation at the maximum reported minutes.
    for(bool known:{false,true}) for(int m:{0,1,2,10,59,60,1024,65533,65534,65535,100000}){
        for(int s=-32;s<=32;++s){
            int seconds=60*m+s;unsigned expected=65535;
            if(known&&seconds>0)expected=unsigned(std::clamp<long>(std::lround((long double)seconds/60),1,65534));
            CHECK(firmwareMinutes(known,seconds)==expected);
        }
    }
}
static void r106(){
    using namespace erhaipower;
    // Percentage/time-to-empty notification reserve state only: a clock
    // regression cannot prove sustained battery drain on external power.
    for(uint64_t now:{0ull,1ull,9999ull})for(int percent:{2,5,10}){
        Reserve r{};PowerValues p{};p.online=true;p.charging=false;p.amperageMa=-90;p.percent=percent;p.toEmpty=100;
        if(!retreat){
            uint64_t start=(1ull<<32)-now-100;
            auto first=reserve(r,p,start);CHECK(first.external&&!first.warn&&!first.critical);
            auto almost=reserve(r,p,start+29999);CHECK(almost.external&&!almost.warn&&!almost.critical);
            auto end=reserve(r,p,start+30000);CHECK(!end.external&&end.warn&&end.critical==(percent==2));
            continue;
        }
        auto first=reserve(r,p,10000);CHECK(first.external&&!first.warn&&!first.critical);
        auto after=reserve(r,p,now);CHECK(after.external&&!after.warn&&!after.critical);
    }
}
static void r107(){
    using namespace sm8750video::stream;
    // FIFO accepted work; mixed synchronous/async requests must wait behind a
    // held async admission even if their credits are already reserved.
    for(unsigned f=0;f<32;++f){
        Ledger h;std::vector<uint64_t> order;std::array<bool,5> blocked{};
        for(unsigned i=0;i<5;++i){
            uint64_t id=10+i;bool hold=(f>>i)&1;uint32_t flag=hold?1u:(i&1?0u:1u);
            CHECK(h.accept(id,flag,!hold)!=nullptr);order.push_back(id);blocked[i]=hold;
        }
        for(unsigned i=0;i<5;++i){
            auto *front=h.nextQueued();
            if(blocked[i]){
                CHECK(front==nullptr);CHECK(h.publish(order[i]));front=h.nextQueued();
            }
            CHECK(front&&front->token==order[i]);
            CHECK(!h.accept(order[i]));
            int slot=h.freeInput();CHECK(slot>=0);
            if(slot>=0){
                CHECK(h.submit(order[i],unsigned(slot)));
                uint64_t returned=0;CHECK(h.ebd(unsigned(slot),&returned)&&returned==order[i]);
                CHECK(h.pictureNoOutput(order[i]));
            }
            CHECK(h.retire(order[i]));
        }
        CHECK(h.pending==0&&h.nextQueued()==nullptr);
    }
}
static void r108(){
    using namespace sm8750video::stream;
    // A synchronous finish cannot be successful before one emission and its
    // acknowledgement, after deadline, or after an already-owned completion.
    for(bool sent:{false,true})for(bool ack:{false,true})for(bool expired:{false,true})for(bool success:{false,true}){
        Completion c;c.begin(0,17,100);
        CHECK(c.claimEmit());CHECK(!c.claimEmit());
        c.sent(sent);if(ack)CHECK(c.ack()==sent);
        const bool valid=!success||(sent&&ack&&!expired);
        CHECK(c.claimReply(success,expired?8100:8099)==(valid?17u:0u));
        if(valid){CHECK(c.claimReply(false,9000)==0);CHECK(!c.ack());}
        else {CHECK(c.claimReply(false,9000)==17);CHECK(!c.claimEmit());}
    }
}
static uint64_t ceil_to(uint64_t n,uint64_t a){return ((n+a-1)/a)*a;}
static void r109(){
    using namespace sm8750video;
    // Decoder NV12/P010 linear plane geometry (different from previous
    // 4K portrait encoder audit). Independent aligned row/plane formula.
    for(auto id:{caps::CodecId::Avc,caps::CodecId::Hevc,caps::CodecId::Vp9,caps::CodecId::Av1})
      for(unsigned depth:{8u,10u})for(unsigned w:{128u,130u,1904u,1920u,3040u,3840u})
       for(unsigned h:{96u,98u,1080u,1904u,2160u,3040u}){
        session::CodecGeometry g;bool want=depth==8||id!=caps::CodecId::Avc;
        CHECK(g.configure(id,w,h,depth)==want);
        if(!want)continue;
        uint64_t row=ceil_to(w*(depth==10?2u:1u),depth==10?256:128),y=ceil_to(h,32)*row;
        uint64_t total=ceil_to(y+ceil_to(h/2,16)*row,4096);
        CHECK(g.stride==row&&g.uvOffset==y&&g.raw==total);
    }
}
static void r110(){
    using namespace sm8750video;
    // Reconfiguration failure must not leave the previous decoder geometry
    // observable: explicit size/depth failure against stale populated state.
    for(auto id:{caps::CodecId::Avc,caps::CodecId::Hevc,caps::CodecId::Av1})
      for(unsigned depth:{7u,8u,9u,10u,16u})for(unsigned w:{0u,127u,128u,1921u,8194u}){
        session::CodecGeometry g;CHECK(g.configure(id,1920,1080,8)&&g.raw>0);
        bool want=w==128&&(depth==8||(depth==10&&id!=caps::CodecId::Avc));
        CHECK(g.configure(id,w,1080,depth)==want);
        if(!want)CHECK(g.width==0&&g.height==0&&g.raw==0&&g.input==0&&g.scratchBytes(0,8)==0);
        else CHECK(g.width==128&&g.height==1080&&g.raw>0);
    }
}
int main(int argc,char **argv){
    if(argc!=2&&argc!=3)return 2;
    retreat=argc==3&&std::string(argv[2])=="retreat";
    const int r=std::atoi(argv[1]);
    void (*const funcs[])()={r91,r92,r93,r94,r95,r96,r97,r98,r99,r100,r101,r102,r103,r104,r105,r106,r107,r108,r109,r110};
    if(r<91||r>110)return 2;
    funcs[r-91]();std::printf("round=%d checks=%u mismatches=%u\n",r,checks,failures);
    return failures?2:0;
}
