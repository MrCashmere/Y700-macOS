// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Pure source replay. Never opens a device, runs a target link or modifies power state.
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <limits>
#include <string>
#include <vector>
#include "BleReports.h"
#include "TrackpadFeatures.h"
#include "TouchNative.h"
#include "SensorsFixed.h"
#include "SensorsText.h"
#include "PowerValues.h"

static unsigned checks=0, mismatches=0;
#define CK(x) do {++checks;if(!(x)){if(mismatches<10)std::printf("line %d mismatch\n",__LINE__);++mismatches;}}while(0)
using erhaiwire::Contacts; using erhaible::Decoder;
using erhaimt::InputReport;
static unsigned le(const uint8_t *p){return unsigned(p[0])+256u*p[1];}
static unsigned bitfield(const uint8_t *p,unsigned first,unsigned count){unsigned v=0;for(unsigned i=0;i<count;++i) v|=((p[(first+i)/8]>>((first+i)%8))&1u)<<i;return v;}
static void boot(erhaiwire::KeyState &s, std::initializer_list<uint8_t> keys,unsigned mod=0){
    uint8_t b[8]={uint8_t(mod),0};std::copy(keys.begin(),keys.end(),b+2);s.keyboard(b);
}
static void media(erhaiwire::KeyState &s,unsigned a,unsigned b){uint8_t d[]={uint8_t(a),uint8_t(a>>8),uint8_t(b),uint8_t(b>>8)};s.consumer(d);}
static std::vector<unsigned> reportKeys(erhaiwire::KeyState &s){
    uint8_t k[9],u[5];s.reports(k,u);std::vector<unsigned> v;
    for(unsigned i=3;i<9;++i)if(k[i])v.push_back(k[i]);
    return v;
}
static void r171(){
    constexpr unsigned table[]={0x6f,0x70,0xb6,0xcd,0xb5,0xe2,0xe9,0xea,0x224};
    for(unsigned mask=0;mask<512;++mask)for(unsigned pad:{0u,0xfeu}){
        uint8_t bytes[]={2,uint8_t(mask),uint8_t((mask>>8)|pad)};erhaiwire::KeyState s{};
        CK(erhaible::applyKeys(s,bytes)); uint8_t k[9],u[5];s.reports(k,u);
        std::vector<unsigned> chosen;for(unsigned i=0;i<9;++i)if(mask&(1u<<i))chosen.push_back(table[i]);
        chosen.resize(2,0);unsigned esc=0;
        for(unsigned i=0;i<2;++i){esc+=(chosen[i]==0x224);CK(le(u+1+2*i)==(chosen[i]==0x224?0:chosen[i]));}
        CK(reportKeys(s)==(esc?std::vector<unsigned>{0x29}:std::vector<unsigned>{}));
    }
}
static void r172(){
    const std::array<std::pair<unsigned,unsigned>,6> mapped={{{0x70,0x3a},{0x6f,0x3b},{0xb6,0x40},{0xcd,0x41},{0xea,0x44},{0xe9,0x45}}};
    for(auto [a,ka]:mapped)for(auto [b,kb]:mapped) if(a!=b){
        erhaiwire::KeyState s{};
        // Fn via keyboard packet; release Fn AND reorder both held consumer usages.
        boot(s,{0x72});media(s,a,b);CK(reportKeys(s)==std::vector<unsigned>({ka,kb}));
        boot(s,{});media(s,b,a);CK(reportKeys(s)==std::vector<unsigned>({kb,ka}));
        media(s,b,0);CK(reportKeys(s)==std::vector<unsigned>({kb}));media(s,0,a);
        CK(reportKeys(s).empty());uint8_t k[9],u[5];s.reports(k,u);CK(le(u+3)==a);
    }
}
static void r173(){
    // A consumer-as-key masked by six boot keys must emerge when a slot frees.
    for(unsigned key=4;key<20;++key)for(unsigned m=0;m<256;m+=17){
        erhaiwire::KeyState s{};uint8_t b[]={uint8_t(m),0,uint8_t(key),uint8_t(key+1),uint8_t(key+2),uint8_t(key+3),uint8_t(key+4),uint8_t(key+5)};
        s.keyboard(b);media(s,0x224,0);CK(reportKeys(s).size()==6);
        b[7]=0;s.keyboard(b);auto wanted=std::vector<unsigned>{key,key+1,key+2,key+3,key+4,0x29};CK(reportKeys(s)==wanted);
        media(s,0,0);wanted.pop_back();CK(reportKeys(s)==wanted);
        uint8_t k[9],u[5];s.reports(k,u);unsigned expected=0;const unsigned permutation[]={0,1,3,2,6,5,7,6};
        for(unsigned i=0;i<8;++i)if(m&(1u<<i))expected|=1u<<permutation[i];
        CK(k[1]==expected);
    }
}
static void r174(){
    // Overflow one queue while a second (earlier) report remains pending.
    // Its occupancy and release flag must not be affected by that overflow.
    // Toggle readiness so the consumer can see the later report independently.
    for(unsigned overflowing=0;overflowing<2;++overflowing){
        erhaible::Inbox q[2]{};
        for(auto &in:q){in.select(true);in.release=false;}
        const unsigned other=1-overflowing;erhaible::Report r{};
        r.sequence=1;q[other].push(r);
        for(unsigned i=0;i<erhaible::Inbox::capacity;++i){r.sequence=i+2;q[overflowing].push(r);}
        r.sequence=erhaible::Inbox::capacity+2;q[overflowing].push(r);
        CK(q[overflowing].release&&q[overflowing].count==1);
        CK(!q[other].release&&q[other].count==1);
        q[overflowing].release=false;
        CK(erhaible::nextReport(q,overflowing==0,overflowing==1,r));
        CK(r.sequence==erhaible::Inbox::capacity+2);
        CK(erhaible::nextReport(q,true,true,r));CK(r.sequence==1);
        CK(!erhaible::nextReport(q,true,true,r));
    }
    // Independent deque ledger, including both readiness gates and reselection.
    for(unsigned seed=1;seed<=16;++seed){
        erhaible::Inbox q[2]{};std::deque<uint64_t> d[2];bool enabled[2]={false,false}, release[2]={false,false};
        uint32_t rand=seed;uint64_t serial=0;
        for(unsigned step=0;step<1024;++step){
            rand=rand*1664525u+1013904223u;unsigned i=(rand>>5)&1,op=(rand>>24)%11;
            if(op<6){erhaible::Report r{};r.sequence=++serial;r.bytes[0]=uint8_t(i+1);q[i].push(r);
                if(enabled[i]){if(d[i].size()==erhaible::Inbox::capacity){d[i].clear();release[i]=true;}d[i].push_back(serial);}}
            else if(op<8){bool flag=bool(rand&8);q[i].select(flag);if(flag!=enabled[i]){d[i].clear();release[i]=true;enabled[i]=flag;}}
            else if(op==8){q[i].release=false;release[i]=false;}
            else {bool a=rand&1,b=rand&2;auto pick=[&](){if(a&&!d[0].empty()&&(!b||d[1].empty()||d[0].front()<d[1].front()))return 0;if(b&&!d[1].empty())return 1;return -1;}();
                erhaible::Report got{};CK(erhaible::nextReport(q,a,b,got)==(pick>=0));if(pick>=0){CK(got.sequence==d[pick].front());CK(got.bytes[0]==pick+1);d[pick].pop_front();}}
            for(unsigned k=0;k<2;++k){CK(q[k].count==d[k].size());CK(q[k].enabled==enabled[k]);CK(q[k].release==release[k]);}
        }
    }
}
static auto ble(const std::vector<unsigned>& ids){
    std::array<uint8_t,Decoder::reportSize> r{};r[0]=3;r[28]=uint8_t(ids.size());
    for(unsigned i=0;i<ids.size();++i){unsigned id=ids[i];r[1+5*i]=uint8_t(id*16+3);r[2+5*i]=uint8_t(id+1);r[4+5*i]=uint8_t(2*id+1);}
    return r;
}
static void r175(){
    // Four continuing IDs in all arrival orders and a new ID inserted at every wire index.
    std::array<unsigned,4> perm={1,4,7,13};
    do{
        for(unsigned place=0;place<=4;++place){
            Decoder s{};auto old=ble({1,4,7,13});CK(s.update(old.data(),old.size()));auto before=s;
            std::vector<unsigned> next(perm.begin(),perm.end());next.insert(next.begin()+place,15);
            auto n=ble(next);CK(s.update(n.data(),n.size()));
            for(unsigned slot=0;slot<4;++slot){CK(s.ids[slot]==before.ids[slot]);CK(s.state.slots[slot].x==s.ids[slot]+1);}
            CK(s.ids[4]==15);Contacts mid{};CK(!s.releaseReplaced(before,mid));
        }
    }while(std::next_permutation(perm.begin(),perm.end()));
}
static void r176(){
    // All subsets of replaced slots with full occupancy: report an intervening lift,
    // then MT2 frames must encode release phase 7 and fresh phase 3, continuing phase 4.
    for(unsigned mask=0;mask<32;++mask){
        Decoder old{},next{};auto a=ble({0,1,2,3,4});CK(old.update(a.data(),a.size()));next=old;
        std::vector<unsigned> ids;for(unsigned i=0;i<5;++i)ids.push_back(mask&(1<<i)?i+8:i);
        auto b=ble(ids);CK(next.update(b.data(),b.size()));Contacts mid{};bool split=next.releaseReplaced(old,mid);CK(split==bool(mask));
        if(split){InputReport lift{},fresh{};lift.encode(old.state,mid,erhaimt::surface,120);fresh.encode(mid,next.state,erhaimt::surface,121);
            CK(lift.length==57&&fresh.length==57);for(unsigned i=0;i<5;++i){
                CK((lift.bytes[12+9*i+3]>>5)==((mask&(1<<i))?7:4));
                CK((fresh.bytes[12+9*i+3]>>5)==((mask&(1<<i))?3:4));
            }}
    }
}
static void r177(){
    // Palm cancellation fails to publish several times. A successful release must precede
    // new contacts; while palm blocked, an all-up observation clears blockage only.
    for(unsigned failures=0;failures<12;++failures){
        erhaimt::Trackpad p{};Contacts down{};down.slots[0]={4,8,3};
        unsigned attempt=0;auto accept=[&](const Contacts &, const Contacts &){return true;};
        p.publish(down,accept);Contacts palm=down;palm.slots[0].flags=2;
        auto send=[&](const Contacts &last,const Contacts &next){CK(last.slots[0].down());CK(!next.occupied());return attempt++>=failures;};
        p.publish(palm,send);CK(p.palmBlocked);
        for(unsigned i=0;i<failures+1;++i)p.publish(palm,send);
        CK(!p.delivered.occupied());CK(!p.resync);CK(p.palmBlocked);
        Contacts allup{};p.publish(allup,accept);CK(!p.palmBlocked);CK(!p.delivered.occupied());
        p.publish(down,accept);CK(p.delivered.slots[0].down());
    }
}
static void r178(){
    // DB aggregate, feature-info query, and exact/one-short capacities cooperate
    // for every supported selector and independent encoded page size table.
    const std::array<std::pair<unsigned,unsigned>,9> pages={{{2,2},{0xc8,2},{0xd1,2},{0xd3,13},{0xd0,16},{0xa1,7},{0xd9,17},{0x7f,5},{0xdb,74}}};
    for(bool enabled:{false,true})for(auto [id,n]:pages){
        erhaimt::Features f{0,enabled};uint8_t selector[]={1,uint8_t(id)};
        auto surf=erhaimt::surface;CK(f.set(1,selector,2,surf));
        for(unsigned cap=0;cap<=6;++cap){
            erhaimt::FeatureReport out{};auto result=f.get(1,surf,cap,out);CK(result==(cap<5?erhaimt::GetResult::shortBuffer:erhaimt::GetResult::success));
            CK(out.length==5&&out.bytes[1]==id&&le(out.bytes+3)==n-1);
        }
        for(unsigned cap:{n-1,n,n+1}){
            erhaimt::FeatureReport out{};auto result=f.get(id,surf,cap,out);CK(result==(cap<n?erhaimt::GetResult::shortBuffer:erhaimt::GetResult::success));CK(out.length==n);
        }
        uint8_t bad[]={1,0xfe};CK(!f.set(1,bad,2,surf));CK(f.selector==id);
    }
}
static void r179(){
    // Decode the D9 page independently for odd/even logical surfaces,
    // at both asymmetric limits of the signed frame-31 coordinate range.
    for(int x:{1,2,99,100,8190,8191})for(int y:{1,2,101,102,8190,8191}){
        erhaimt::Surface s{x,y,unsigned(10*x+9),unsigned(11*y+1)};erhaimt::Features f{};
        erhaimt::FeatureReport o{};CK(f.get(0xd9,s,17,o)==erhaimt::GetResult::success);
        CK(bitfield(o.bytes+1,0,32)==s.width);CK(bitfield(o.bytes+5,0,32)==s.height);
        auto s16=[](unsigned v){return v>=32768?int(v)-65536:int(v);};
        int xmin=s16(le(o.bytes+9)), xmax=s16(le(o.bytes+13)),ymin=s16(le(o.bytes+11)), ymax=s16(le(o.bytes+15));
        CK(xmax-xmin==2*x);CK(ymax-ymin==2*y);
        CK(xmin==-2*(x/2));CK(ymax==5000+2*(y/2));
    }
}
static void r180(){
    // Monotonic host clock versus modulo-21-bit MT2 wire timestamp, button bit
    // must not disturb time; includes consecutive multiple frames at the wrap.
    for(uint64_t base:{0ull,2047ull,2097149ull,4194302ull,1ull<<32})for(unsigned button=0;button<4;++button){
        erhaimt::FrameClock clock{};Contacts prev{},next{};next.buttons=button;
        uint64_t expected=base;
        for(unsigned j=0;j<12;++j){
            uint64_t requested=base+j/3;expected=j==0?base:std::max(requested,expected+1);
            uint64_t ms=clock.next(requested);CK(ms==expected);InputReport o{};o.encode(prev,next,erhaimt::surface,ms);
            CK(bitfield(o.bytes+9,3,21)==(expected&0x1fffff));CK((o.bytes[9]&7)==bool(button));
        }
    }
}
using namespace erhaitouch;
static void native(NativeRouter &r,const std::vector<NativeContact> &v,NativeOut &o){nativeUpdate(r,v.data(),v.size(),3040,1904,o);}
static void r181(){
    // When all eight slots are occupied, same-frame departing slots must not
    // be immediately re-used. A subsequent sample may admit the new contact.
    for(unsigned mask=1;mask<256;++mask){
        NativeRouter r{};NativeOut o{};std::vector<NativeContact> a,b;
        for(unsigned i=0;i<8;++i){a.push_back({uint8_t(i+1),false,int(i*100),int(i*60)});
            b.push_back({uint8_t((mask&(1<<i))?31+i:i+1),false,int(i*100+1),int(i*60+1)});}
        native(r,a,o);CK(o.count==1);native(r,b,o);CK(o.count==1);
        unsigned removed=std::popcount(mask);CK(r.ups==removed);CK(r.full==removed);
        for(unsigned i=0;i<8;++i)CK(r.slot[i].state==((mask&(1<<i))?NativeSlotState::lifting:NativeSlotState::touching));
        native(r,b,o);CK(r.downs==8+removed);for(unsigned i=0;i<8;++i)CK(r.slot[i].track==b[i].id&&r.slot[i].state==NativeSlotState::touching);
    }
}
static void r182(){
    // Palm of any followed finger triggers precise cancel then release of every
    // active slot. No fresh finger admitted until an empty frame, including when
    // report population has eight contacts.
    for(unsigned n=1;n<=8;++n)for(unsigned palm=0;palm<n;++palm){
        NativeRouter r{};NativeOut o{};std::vector<NativeContact> v;
        for(unsigned i=0;i<n;++i)v.push_back({uint8_t(i+1),false,100,200});
        native(r,v,o);v[palm].palm=true;native(r,v,o);CK(o.count==2&&r.blocked&&r.cancels==1);
        for(unsigned i=0;i<n;++i){CK(o.report[0][1+6*i]==15);CK(o.report[1][1+6*i]==4);CK(o.report[0][2+6*i]==i+1);}
        native(r,{{99,false,1,1}},o);CK(o.count==0&&r.blocked);native(r,{},o);CK(o.count==0&&!r.blocked);
        native(r,{{99,false,1,1}},o);CK(o.count==1&&r.slot[0].track==99);
    }
}
static void r183(){
    // An ordinary lift from a non-empty sequence must preserve the last
    // coordinates, mark Valid without Tip, and emit exactly once. Cancel/reset
    // of idle/lifting slots may not create phantom reports.
    for(unsigned n=1;n<=8;++n)for(unsigned mask=0;mask<(1u<<n);++mask){
        NativeRouter r{};NativeOut o{};std::vector<NativeContact> v,w;
        for(unsigned i=0;i<n;++i){v.push_back({uint8_t(i+1),false,int(100+i),int(500+i)});if(mask&(1<<i))w.push_back(v.back());}
        native(r,v,o);auto prev=o;native(r,w,o);CK(o.count==1);
        for(unsigned i=0;i<n;++i)if(!(mask&(1<<i))){CK(o.report[0][1+6*i]==4);CK(std::memcmp(o.report[0]+3+6*i,prev.report[0]+3+6*i,4)==0);}
        native(r,{},o);CK(o.count==!w.empty());CK(nativeIdle(r));nativeCancel(r,o);CK(o.count==0&&nativeIdle(r));
    }
}
static void r184(){
    // Prior R95 explicitly excluded saturation. Test INT32_MIN on every axis,
    // each inverse permutation and each negation, with other coordinates at limits.
    std::array<uint8_t,3> p={0,1,2};do{for(unsigned sign=0;sign<8;++sign)for(unsigned axis=0;axis<3;++axis){
        SfxAxes m{};for(unsigned i=0;i<3;++i){m.src[i]=p[i];m.neg[i]=(sign>>i)&1;}
        int32_t in[]={INT32_MAX,17,INT32_MAX};in[axis]=INT32_MIN;int32_t o[3];sfx_axes_apply(&m,in,o);
        for(unsigned i=0;i<3;++i){int64_t exact=in[p[i]];if(sign&(1<<i))exact=-exact;CK(o[i]==std::clamp(exact,int64_t(INT32_MIN),int64_t(INT32_MAX)));}
    }}while(std::next_permutation(p.begin(),p.end()));
}
static void r185(){
    // Every exponent, both signs, representative subnormal/normal/NaN payloads:
    // positive finite classification and sorted positive-rate bit ordering.
    for(unsigned e=0;e<256;++e)for(unsigned frac:{0u,1u,0x3fffffu,0x400000u,0x7fffffu})for(unsigned sign=0;sign<2;++sign){
        uint32_t bits=(sign<<31)|(e<<23)|frac;float f=std::bit_cast<float>(bits);
        CK(bool(sfx_positive(bits))==(std::isfinite(f)&&f>0));
        if(sfx_positive(bits)&&bits<0x7f7fffff)CK(std::bit_cast<float>(bits+1)>f);
    }
}
static void r186(){
    // Malformed last group after two prior valid groups must leave ALL three
    // maps unchanged for every truncation and duplicate-axis variant.
    const std::string first="a-y+x+z,g+z-y+x,m";
    std::array<std::string,8> bad={"+x+y","+x+y+","-x-x+z","+x+y+w","+x+y+z,","+x+y+z.m+x+y+z","*x+y+z",""};
    for(unsigned seed=0;seed<8;++seed)for(auto &suffix:bad){
        SfxAxes a[3]{};for(unsigned i=0;i<3;++i){sfx_axes_identity(&a[i]);a[i].neg[(seed+i)%3]=1;}
        SfxAxes old[3]={a[0],a[1],a[2]};
        std::string text=first+suffix;CK(sfx_axes_parse(text.c_str(),a,a+1,a+2)==-1);CK(std::memcmp(a,old,sizeof a)==0);
    }
}
static void r187(){
    // Actual sensor logging combines float->signed milli conversion with the
    // bounded decimal builder. Independent long-double and snprintf oracle,
    // compare every truncation boundary while checking both sentinels.
    for(float value:{-2147483.75f,-1000.125f,-12.999f,-0.0005f,0.0f,0.0005f,1.2345f,12.999f,1000.125f,2147483.75f}){
        auto exact=std::clamp(std::round((long double)value*1000), (long double)INT32_MIN,(long double)INT32_MAX);
        int32_t m=sfx_milli(std::bit_cast<uint32_t>(value));CK(m==exact);
        int64_t ref=(int64_t)exact;char expected[64];std::snprintf(expected,sizeof expected," x=%s%lld.%03lld",ref<0?"-":"",(long long)std::abs(ref)/1000,(long long)std::abs(ref)%1000);
        for(unsigned cap=0;cap<32;++cap){char b[40];std::memset(b,'#',sizeof b);SntText t; snt_start(&t,b+1,cap);snt_km(&t,"x",m);
            CK(b[0]=='#'&&b[cap+1]=='#');if(cap){std::string want(expected);want.resize(std::min<size_t>(want.size(),cap-1));CK(std::string(b+1)==want);}}
    }
}
using namespace erhaipower;
static void r188(){
    // Last valid cycle count must remain unchanged across arbitrary runs of
    // unavailable readings even if untrusted value fields vary.
    for(unsigned mask=0;mask<256;++mask){PackCycles p{};bool known=false;uint32_t expected=0;
        for(unsigned i=0;i<8;++i){bool valid=mask&(1<<i);uint32_t v=(i%2)?UINT32_MAX-i:i;
            if(valid){known=true;expected=v;}CK(p.update(valid,v)==known);CK(p.count==expected);CK(p.known==known);}
    }
}
static void r189(){
    // A known USB-PD menu is read-only. Mixed source-object kinds: fixed,
    // unsupported battery, variable, PPS, unsupported EPR, zero-limit.
    const uint32_t sample[7]={(100u<<10)|300u,0x40000000u|(180u<<20)|200u,0x80000000u|(180u<<20)|200u,0xc0000000u|(110u<<17)|60u,0xd0000000u|(110u<<17)|60u,(200u<<10), (400u<<10)|150u};
    const std::array<UsbHvcEntry,7> expected={{{5000,3000},{0,0},{9000,2000},{11000,3000},{0,0},{0,0},{20000,1500}}};
    std::array<unsigned,7> p={0,1,2,3,4,5,6};unsigned reps=0;
    do{uint32_t words[7];for(unsigned i=0;i<7;++i)words[i]=sample[p[i]];
        for(unsigned selected=1;selected<=7;++selected){UsbHvcEntry out[7]{};uint32_t index=99;unsigned n=decodeUsbHvcMenu(words,7,out,selected,&index);CK(n==4);
            unsigned at=0, wantedIndex=0;for(unsigned i=0;i<7;++i){auto e=expected[p[i]];if(!e.maxMv)continue;if(selected==i+1)wantedIndex=at;CK(out[at].maxMv==e.maxMv&&out[at].maxMa==e.maxMa);++at;}CK(index==wantedIndex);}
        ++reps;
    }while(std::next_permutation(p.begin(),p.end())&&reps<512);
}
static void r190(){
    // Beyond R106 initial threshold: once weak-source warning is latched,
    // a noncharging idle source remains battery-reported, while real charging
    // clears the latch and a new drain restarts the full settle interval.
    for(unsigned percent:{1u,2u,5u,10u})for(uint64_t epoch:{0ull,1000ull,1ull<<32})for(unsigned idle:{0u,30000u,120000u}){
        Reserve r{};PowerValues p{};p.online=true;p.percent=percent;p.amperageMa=-20;p.toEmpty=40;p.toFull=30;
        auto a=reserve(r,p,epoch);CK(a.external&&!a.critical);auto b=reserve(r,p,epoch+30000);CK(!b.external&&b.warn&&b.remaining==40&&b.critical==(percent<=2));
        p.amperageMa=0;auto c=reserve(r,p,epoch+30001+idle);CK(!c.external&&c.warn&&c.remaining==40&&!c.critical);
        p.amperageMa=50;p.charging=true;auto d=reserve(r,p,epoch+30002+idle);CK(d.external&&!d.warn&&d.remaining==30&&!d.critical);
        p.amperageMa=-20;p.charging=false;auto e=reserve(r,p,epoch+30003+idle);CK(e.external&&!e.warn);
        auto f=reserve(r,p,epoch+60002+idle);CK(f.external);auto g=reserve(r,p,epoch+60003+idle);CK(!g.external&&g.warn);
    }
}
int main(int argc,char **argv){
    if(argc!=2)return 64;
    unsigned round=std::strtoul(argv[1],nullptr,10);
    using Fn=void(*)(); Fn f[]={r171,r172,r173,r174,r175,r176,r177,r178,r179,r180,r181,r182,r183,r184,r185,r186,r187,r188,r189,r190};
    if(round<171||round>190)return 64;
    f[round-171]();std::printf("round=%u checks=%u mismatches=%u\n",round,checks,mismatches);
    return mismatches?2:0;
}
