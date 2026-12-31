// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Portable production header checks. Fake lamp bus and callbacks only,
// no platform calls or access to any device/display registers.
#include "BacklightLogic.h"
#include "GopDensity.h"
#include "GopFence.h"
#include "GopFrameInfo.h"
#include "GopPanelPower.h"
#include "GopShotDiagnostics.h"
#include "DpuClean.h"
#include "DpuCadence.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
using V = std::vector<uint64_t>;
static unsigned fails = 0;
static void emit(unsigned id, const V &a, const V &e) {
    std::printf("%u|",id);
    for (auto x:a) std::printf("%llu,", (unsigned long long)x);
    std::printf("|");
    for (auto x:e) std::printf("%llu,", (unsigned long long)x);
    std::puts("");
    fails += a != e;
}
static void append(V &to,const V &v){to.insert(to.end(),v.begin(),v.end());}
using namespace erhaibacklight;
// A simple two-lamp memory bus. A rejected operation is logged but does not
// mutate its destination; a dropped store returns success but doesn't latch.
// No real register reader or writer is present in this executable.
struct Fake {
    uint8_t cell[2][0x16]{};
    V traffic;
    unsigned reads=0,writes=0,nap=0;
    unsigned failRead=0,failWrite=0,dropWrite=0,failLamp=2;
    void (*readHook)(void*)=nullptr;
    void *hookContext=nullptr;
    static uint64_t op(unsigned lamp,unsigned reg,unsigned val){return 1000000ull+lamp*100000+reg*256+val;}
    static uint64_t delay(unsigned ms){return 2000000ull+ms;}
    void seed(unsigned lamp,unsigned code,uint8_t ctl,uint8_t sinks) {
        cell[lamp][1]=ctl;cell[lamp][8]=sinks;cell[lamp][4]=uint8_t(code&7);
        cell[lamp][5]=uint8_t(code>>3);
    }
    bool read(unsigned i,uint8_t reg,uint8_t &v) {
        ++reads;
        if(readHook)readHook(hookContext);
        if(reads==failRead||i==failLamp)return false;
        v=cell[i][reg];
        return true;
    }
    bool write(unsigned i,uint8_t reg,uint8_t v) {
        ++writes;traffic.push_back(op(i,reg,v));
        if(writes==failWrite)return false;
        if(writes!=dropWrite)cell[i][reg]=v;
        return true;
    }
    void sleep(unsigned ms){++nap;traffic.push_back(delay(ms));}
    bool apply(unsigned code,bool on,LampState (&rb)[2]){
        return applyLamps(*this,[&](unsigned ms){sleep(ms);},code,on,0x37u,rb);
    }
};
static V lamps(const LampState (&s)[2]) {
    return {s[0].code,s[0].control,s[0].sinks,s[1].code,s[1].control,s[1].sinks};
}
static V both(unsigned code,unsigned ctl,unsigned sinks){return {code,ctl,sinks,code,ctl,sinks};}
static V result(bool ok,const Fake &m,const LampState (&s)[2]) {
    V v{ok,m.reads,m.writes,m.nap};append(v,lamps(s));append(v,m.traffic);return v;
}
static V resultExpected(bool ok,unsigned reads,unsigned writes,unsigned naps,const V &s,const V &traffic){
    V v{ok,reads,writes,naps};append(v,s);append(v,traffic);return v;
}
static auto w(unsigned i,unsigned r,unsigned v){return Fake::op(i,r,v);}
static auto d(unsigned t){return Fake::delay(t);}
static V setup(unsigned mask){
    const unsigned reg[]{2,3,0x11,0x15,8}, val[]{0xb3,0xeb,0x76,0xf8,0x77};
    V v;
    for(unsigned j=0;j<5;++j)for(unsigned i=0;i<2;++i)if(mask&(1u<<i))v.push_back(w(i,reg[j],val[j]));
    return v;
}
static V brightness(unsigned mask,unsigned code){
    V v;
    for(unsigned j=0;j<2;++j)for(unsigned i=0;i<2;++i)if(mask&(1u<<i))
        v.push_back(w(i,4+j,j ? code/8 : code%8));
    return v;
}
static void backlight(){
    {
        Fake f;f.seed(0,0x4aa,1,0x77);f.cell[0][4]|=0xf8;
        LampState p{};bool ok=readLampState(f,0,p);
        emit(351,{ok,p.code,p.control,p.sinks,f.reads,f.writes},{1,0x4aa,1,0x77,4,0});
    }
    {
        Fake f;f.seed(0,500,1,0x77);f.seed(1,500,1,0x77);f.failRead=5;
        LampState rb[2]{{17,1,0x71},{18,1,0x72}};
        bool ok=f.apply(1200,true,rb);
        emit(352,result(ok,f,rb),resultExpected(false,5,0,0,{17,1,0x71,18,1,0x72},{}));
    }
    {
        Fake f;f.seed(0,1023,1,0x61);LampState rb[2]{};
        bool ok=f.apply(1023,true,rb);
        V e=setup(2);append(e,brightness(2,1023));append(e,{d(15),w(1,1,1)});
        emit(353,result(ok,f,rb),resultExpected(true,16,8,1,{1023,1,0x61,1023,1,0x77},e));
    }
    {
        Fake f;f.seed(0,15,1,0x73);f.seed(1,31,1,0x77);LampState rb[2]{};
        bool ok=f.apply(2047,true,rb);
        emit(354,result(ok,f,rb),resultExpected(true,16,4,0,{2047,1,0x73,2047,1,0x77},brightness(3,2047)));
    }
    {
        Fake f;f.seed(0,409,1,0x77);f.seed(1,410,1,0x77);LampState rb[2]{};
        bool ok=f.apply(410,true,rb);
        emit(355,result(ok,f,rb),resultExpected(true,16,2,0,both(410,1,0x77),brightness(1,410)));
    }
    {
        Fake f;f.seed(0,127,0,0x77);f.seed(1,0,0,0x40);LampState rb[2]{};
        bool ok=f.apply(0,false,rb);V e=brightness(1,0);append(e,{w(0,8,0),w(1,8,0)});
        emit(356,result(ok,f,rb),resultExpected(true,16,4,0,both(0,0,0),e));
    }
    {
        Fake f;f.seed(0,1371,1,0x77);f.seed(1,13,0,0x41);LampState rb[2]{};
        bool ok=f.apply(0,false,rb);
        V e{w(0,1,0),d(9)};append(e,brightness(3,0));append(e,{w(0,8,0),w(1,8,0)});
        emit(357,result(ok,f,rb),resultExpected(true,16,7,1,both(0,0,0),e));
    }
    {
        Fake f;LampState rb[2]{};
        bool ok=f.apply(1,true,rb);
        V e=setup(3);append(e,brightness(3,1));append(e,{d(15),w(0,1,1),w(1,1,1)});
        emit(358,result(ok,f,rb),resultExpected(true,16,16,1,both(1,1,0x77),e));
    }
    {
        Fake f;f.seed(0,1488,1,0x41);f.seed(1,1488,1,0x7e);LampState rb[2]{};
        bool ok=f.apply(1488,true,rb);
        emit(359,result(ok,f,rb),resultExpected(true,16,0,0,{1488,1,0x41,1488,1,0x7e},{}));
    }
    {
        Fake f;f.seed(0,16,1,0x77);f.seed(1,16,1,0x77);f.dropWrite=3;LampState rb[2]{};
        bool ok=f.apply(24,true,rb);
        emit(360,result(ok,f,rb),resultExpected(false,16,4,0,{16,1,0x77,24,1,0x77},brightness(3,24)));
    }
    {
        Fake f;f.failWrite=3;LampState rb[2]{};
        bool ok=f.apply(700,true,rb);V e=setup(3);e.resize(4);
        emit(361,result(ok,f,rb),resultExpected(false,8,4,0,both(0,0,0),e));
    }
    {
        Fake f;f.failWrite=11;LampState rb[2]{};
        bool ok=f.apply(701,true,rb);V e=setup(3);append(e,{w(0,4,5),w(1,4,5)});
        emit(362,result(ok,f,rb),resultExpected(false,8,12,0,both(0,0,0),e));
    }
    {
        Fake f;f.failWrite=15;LampState rb[2]{};
        bool ok=f.apply(934,true,rb);V e=setup(3);append(e,brightness(3,934));append(e,{d(15),w(0,1,1),w(1,1,1)});
        emit(363,result(ok,f,rb),resultExpected(false,16,16,1,{934,0,0x77,934,1,0x77},e));
    }
    {
        Fake f;f.seed(0,0,0,0x77);f.seed(1,0,0,0x77);f.failWrite=1;LampState rb[2]{};
        bool ok=f.apply(0,false,rb);
        emit(364,result(ok,f,rb),resultExpected(false,16,2,0,{0,0,0x77,0,0,0},{w(0,8,0),w(1,8,0)}));
    }
    {
        V a,e;
        // Policy's four prerequisites; zero is a full off request.
        for(unsigned mask=0;mask<16;++mask){
            PolicyState s{};s.ready=mask&1;s.systemAwake=mask&2;s.displayPower=mask&4;
            s.target=mask&8?1317:0;
            append(a,{s.wantOn(),s.wantCode()});append(e,{mask==15,mask==15?1317u:0u});
        }
        emit(365,a,e);
    }
    {
        V a,e;
        // Orthogonal request flags: compare effective desired state, hardware
        // target dirty/in-flight, and forced capture. No simulated I2C.
        for(unsigned mask=0;mask<64;++mask) {
            PolicyState s{};
            s.ready=1;s.systemAwake=(mask&1)!=0;s.displayPower=(mask&2)!=0;
            s.target=500;s.seq=33;s.appliedSeq=(mask&4)?32:33;s.appliedOk=mask&8;
            bool power=(mask&16)!=0,force=(mask&32)!=0;
            unsigned newCode=701; bool newPower=false;
            unsigned before=s.systemAwake&&s.displayPower?500:0;
            unsigned after=s.systemAwake&&!power&&s.displayPower?701:0;
            bool changed=force||before!=after||(!(mask&4)&&!(mask&8));
            bool r=s.updateRequest(power,newCode,newPower,force);
            append(a,{r,s.seq,s.target,s.displayPower,s.wantCode()});
            append(e,{changed,changed?34u:33u,power?500u:701u,!power&&bool(mask&2),after});
        }
        emit(366,a,e);
    }
    {
        Fake f;LampState rb[2]{};unsigned callbacks=0,queries=0;
        bool ok=syncLamps(f,[&](unsigned ms){f.sleep(ms);},0x37,
            [&](bool &r,unsigned &c,bool &on,uint64_t &seq){++queries;r=false;c=123;on=true;seq=1;},
            [&](uint64_t,bool,unsigned,bool,const LampState*){++callbacks;},rb);
        emit(367,{ok,queries,callbacks,f.reads,f.writes,f.nap},{0,1,0,0,0,0});
    }
    {
        V a,e;
        for(unsigned retries:{0u,1u,2u,4u}){
            Fake f;f.failLamp=0;LampState rb[2]{};unsigned callbacks=0,queries=0;
            bool ok=syncLamps(f,[&](unsigned ms){f.sleep(ms);},0x37,
                [&](bool &r,unsigned &c,bool &on,uint64_t &seq){++queries;r=true;c=123;on=true;seq=55;},
                [&](uint64_t seq,bool status,unsigned code,bool on,const LampState*){
                    ++callbacks;append(a,{seq,status,code,on});},rb,retries);
            append(a,{ok,queries,callbacks,f.reads,f.writes});
            append(e,{55,0,123,1,0,retries+3,1,retries+1,0});
        }
        emit(368,a,e);
    }
    {
        // A failed read and a new request arrive together. The old target's
        // remaining retry budget must not be used to send its stale brightness.
        Fake f;f.failRead=1;LampState rb[2]{};uint64_t sequence=11;V applied;
        f.readHook=[](void *p){*static_cast<uint64_t*>(p)=12;};f.hookContext=&sequence;
        bool ok=syncLamps(f,[&](unsigned ms){f.sleep(ms);},0x37,
            [&](bool &r,unsigned &c,bool &on,uint64_t &seq){r=true;seq=sequence;c=sequence==11?555:0;on=sequence==11;},
            [&](uint64_t seq,bool status,unsigned code,bool on,const LampState*){
                append(applied,{seq,status,code,on});},rb,2);
        emit(369,{ok,f.reads,f.writes,f.nap,applied.at(0),applied.at(1),applied.at(2),applied.at(3),
                    applied.at(4),applied.at(5),applied.at(6),applied.at(7)},
                  {1,17,0,0,11,0,555,1,12,1,0,0});
    }
    {
        // Withdrawal of readiness while a failed attempt is in flight:
        // exit without repowering and report failure for the consumed seq.
        Fake f;f.failRead=1;LampState rb[2]{};bool ready=true;V applied;
        f.readHook=[](void *p){*static_cast<bool*>(p)=false;};f.hookContext=&ready;
        bool ok=syncLamps(f,[&](unsigned ms){f.sleep(ms);},0x37,
            [&](bool &r,unsigned &c,bool &on,uint64_t &seq){r=ready;c=555;on=true;seq=19;},
            [&](uint64_t seq,bool status,unsigned code,bool on,const LampState*){append(applied,{seq,status,code,on});},rb);
        V a{ok,f.reads,f.writes,f.nap};append(a,applied);
        emit(370,a,{0,1,0,0,19,0,555,1});
    }
    {
        // Log uses readback validity, not just numerically zero lamps. Check
        // bounded buffer writes as well, with immutable neighboring sentinel.
        LampState s[2]{};
        struct Guard {char buf[32];char tail[8];} x{};
        std::memset(x.tail,'Q',sizeof x.tail);
        formatSleepLine(x.buf,sizeof x.buf,901,false,s);
        V a{std::strncmp(x.buf,"ErhaiBacklight: sleep #901:",std::strlen("ErhaiBacklight: sleep #901:"))==0,
            x.buf[31]=='\0',std::all_of(x.tail,x.tail+8,[](char c){return c=='Q';})};
        char full[160];formatSleepLine(full,sizeof full,901,false,s);
        a.push_back(std::strstr(full,"lamps ON ")!=nullptr);
        formatSleepLine(full,sizeof full,901,true,s);a.push_back(std::strstr(full,"lamps off ")!=nullptr);
        s[1].sinks=0x40;formatSleepLine(full,sizeof full,901,true,s);a.push_back(std::strstr(full,"lamps ON ")!=nullptr);
        emit(371,a,{1,1,1,1,1,1});
    }
}

static V pp(const gopcompose::PanelPower &p) {
    return {p.wantedOn,p.pending,p.ready,p.wakeComplete,p.canPresent()};
}
static void gop(){
    using gopcompose::PanelPower;
    {
        PanelPower p;bool on=false;
        V a{p.begin(on),on,p.request(true)};append(a,pp(p));
        emit(372,a,{0,0,0,1,0,1,0,1});
    }
    {
        PanelPower p;V a;
        // Multiple off/on/off requests before worker selection: one pending
        // request, with final desired state, not three hardware operations.
        append(a,{p.request(false),p.request(true),p.request(false),p.request(false)});
        bool on=true;append(a,{p.begin(on),on});append(a,pp(p));
        p.finish(on);append(a,pp(p));append(a,{p.begin(on),on});
        emit(373,a,{1,1,1,0,1,0, 0,0,0,0,0, 0,0,0,0,0, 0,0});
    }
    {
        // A previous wake's completion must not publish while a new blank is pending.
        PanelPower p;bool on=false;V a;
        p.request(false);p.begin(on);p.finish(on);
        p.request(true);append(a,{p.begin(on),on});
        p.request(false);p.finish(on);append(a,pp(p));
        append(a,{p.begin(on),on});p.finish(on);append(a,pp(p));
        emit(374,a,{1,1, 0,1,1,0,0, 1,0, 0,0,0,0,0});
    }
    {
        // Blank began before a user requested wake. The old blank completes,
        // but the display remains unavailable until the real wake finishes.
        PanelPower p;bool on=true;V a;
        p.request(false);append(a,{p.begin(on),on});
        p.request(true);p.finish(on);append(a,pp(p));
        append(a,{p.begin(on),on});append(a,pp(p));
        p.finish(on);append(a,pp(p));
        emit(375,a,{1,0, 1,1,0,0,0, 1,1, 1,0,0,0,0, 1,0,1,1,1});
    }
    {
        // On→off→on during one in-flight wake is a distinct issue from the
        // last-wanted test: same final desired state does not erase pending
        // work, and a second wake completion owns the publication.
        PanelPower p;bool on=true;V a;
        p.request(false);p.begin(on);p.finish(on);
        p.request(true);p.begin(on);p.request(false);p.request(true);
        p.finish(on);append(a,pp(p));append(a,{p.begin(on),on});
        p.finish(on);append(a,pp(p));
        emit(376,a,{1,1,1,0,0, 1,1, 1,0,1,1,1});
    }
    {
        using namespace gopfence;
        // Distinguish call-result precedence from returned GPU status; every
        // callback receives exactly the requested fence and deadline once.
        const int32_t status[]={kSuccess,kNotResponding,kTimeout,kNotReady,-2};
        V a,e;
        for(unsigned result:{0u,1u,2u})for(unsigned s=0;s<5;++s)for(uint32_t f:{1u,123u,UINT32_MAX})
            for(uint64_t deadline:{uint64_t(0),uint64_t(123456789),UINT64_MAX}){
                unsigned calls=0;uint32_t gotF=0;uint64_t gotD=0;
                auto o=wait(f,deadline,[&](uint32_t x,uint64_t y,int32_t *out){
                    ++calls;gotF=x;gotD=y;*out=status[s];
                    return result==0?kSuccess:result==1?kTimeout:kNotReady;
                });
                unsigned want=(result||s>2)?3:s;
                append(a,{unsigned(o),drawable(o),calls,gotF,gotD});
                append(e,{want,want==0,1,f,deadline});
            }
        emit(377,a,e);
    }
    {
        // Success from dispatch without any status write cannot mark a frame
        // retired. Verify sentinel initialization and subsequent independent call.
        using namespace gopfence;
        int32_t aStatus=123,bStatus=123;
        auto missing=wait(5,0,[&](uint32_t,uint64_t,int32_t *out){aStatus=*out;return kSuccess;});
        auto valid=wait(6,0,[&](uint32_t,uint64_t,int32_t *out){bStatus=*out;*out=kSuccess;return kSuccess;});
        emit(378,{unsigned(missing),drawable(missing),uint32_t(aStatus),unsigned(valid),drawable(valid),uint32_t(bStatus)},
            {3,0,uint32_t(kNotReady),0,1,uint32_t(kNotReady)});
    }
    {
        // Actual FC geometry and scaling lengths; independent 25.4 mm/inch
        // rational oracle, including exact half-DPI rounding and unknown mm.
        V a,e;
        for(unsigned px:{0u,1u,5u,10u,1904u,3040u,952u,1520u,3840u,7680u,65535u})
            for(unsigned mm:{0u,1u,4u,8u,118u,190u,255u,1000u,4000u}){
                a.push_back(gopdisplay::dotsPerInch(px,mm));
                if(!mm)e.push_back(0);
                else {
                    uint64_t num=uint64_t(px)*254,den=uint64_t(mm)*10;
                    e.push_back(num/den+(num%den*2>=den));
                }
            }
        emit(379,a,e);
    }
    {
        // Read all FrameInfo keys using a poisoned 64-byte output buffer, in
        // nonsequential order. Check semantic name bytes, transport metadata,
        // every trailing zero, and both neighboring sentinels.
        const char *names[]{"Presentation_time","Presentation_delta","Requested_presentation","Flags","CA_mode"};
        V a,e;
        for(unsigned i:{4u,1u,0u,3u,2u,4u}){
            struct X{uint8_t before;char key[64];uint8_t after;} x{};
            x.before=0x50;x.after=0xa5;std::memset(x.key,0xcc,sizeof x.key);
            unsigned count=99,mask=99;
            bool ok=gopframeinfo::supported(i,&count,&x.key,&mask);
            append(a,{ok,count,mask,x.before,x.after});append(e,{1,5,0,0x50,0xa5});
            for(unsigned j=0;j<64;++j){a.push_back(uint8_t(x.key[j]));e.push_back(j<std::strlen(names[i])?uint8_t(names[i][j]):0);}
        }
        emit(380,a,e);
    }
    {
        // Error queries still publish classic-transport metadata and wipe stale
        // prior keys; the callers can distinguish the false return.
        V a,e;
        for(unsigned i:{5u,6u,4294967294u,UINT32_MAX}){
            char out[64];unsigned count=100,mask=100;
            bool prep=gopframeinfo::supported(0,&count,&out,&mask);
            bool ok=gopframeinfo::supported(i,&count,&out,&mask);
            append(a,{prep,ok,count,mask});append(e,{1,0,5,0});
            for(char c:out){a.push_back(uint8_t(c));e.push_back(0);}
        }
        emit(381,a,e);
    }
    {
        // Measured host threads: all concurrent callers increment the matching
        // reason exactly once; per-reason return values are a gap-free range.
        // No driver lock, real screenshot, or platform scheduling claim.
        using namespace gopshot;
        BusyCounts counts{};
        constexpr unsigned n=4,steps=300;
        std::array<std::array<V,6>,n> values;
        std::array<std::thread,n> work;
        for(unsigned t=0;t<n;++t)work[t]=std::thread([&,t]{
            for(unsigned k=0;k<steps;++k){
                unsigned reason=(k+t*3)%6;
                values[t][reason].push_back(counts.record(BusyReason(reason)));
            }
        });
        for(auto &th:work)th.join();
        V a,e;
        for(unsigned r=0;r<6;++r){
            V all;
            for(auto &v:values)append(all,v[r]);
            std::sort(all.begin(),all.end());
            a.push_back(counts.byReason[r]);e.push_back(n*steps/6);
            append(a,all);for(unsigned i=1;i<=n*steps/6;++i)e.push_back(i);
        }
        emit(382,a,e);
    }
}
using sm8750dpu::flip::CleanPages;
using sm8750dpu::flip::CleanReason;
using sm8750dpu::flip::CleanEpoch;
using sm8750dpu::flip::cachePages;
using sm8750dpu::flip::cleanEligibility;
using Action=CleanEpoch::Action;
static V ep(const CleanEpoch::Result &r,const CleanEpoch &s,const V &events) {
    V v{unsigned(r.action),unsigned(r.reason),s.initialized};append(v,events);return v;
}
struct Prep {
    CleanEpoch epoch{};
    V events;
    bool fullOk=true,rangeOk=true;
    CleanReason after=CleanReason::eligible;
    V run(CleanReason reason){
        events.clear();
        auto r=epoch.prepare(reason,
            [&](bool full){events.push_back(full?1:2);return full?fullOk:rangeOk;},
            [&]{events.push_back(3);return after;},
            [&]{events.push_back(4);});
        return ep(r,epoch,events);
    }
};
static void cache(){
    {
        // Entire retained backing is visited in page order, even when the
        // first page isn't write-combined. Fixture page IDs deliberately
        // noncontiguous; attribute bits outside the cache mask are irrelevant.
        V a,e;
        for(unsigned bad=0;bad<5;++bad)for(unsigned kind=0;kind<4;++kind){
            unsigned calls=0;V pages,attrs;
            const unsigned ids[]{9,17,99,10,2};
            auto p=cachePages(5,[&](unsigned i){pages.push_back(i);return ids[i];},
                [&](unsigned id,unsigned &value){
                    attrs.push_back(id);unsigned slot=calls++;
                    value=slot==bad&&kind==1?5u:slot==bad&&kind==2?0x11u:0x13u;
                    return slot!=bad||kind!=3;
                },7,3);
            append(a,{p.wc,p.other,p.unknown,p.allWriteCombined(),calls});
            append(a,pages);append(a,attrs);
            unsigned other=(kind==1||kind==2),unknown=(kind==3);
            append(e,{5-other-unknown,other,unknown,kind==0,5,0,1,2,3,4,9,17,99,10,2});
        }
        emit(383,a,e);
    }
    {
        // Eligibility never treats write-combined as a bitmask match of
        // the requested mode, and a zero-page allocation isn't evidence.
        V a,e;
        for(unsigned mode:{0u,0x400u,0x401u,0x800u,0x100u,UINT32_MAX})
            for(unsigned wc:{0u,1u,64u})for(unsigned other:{0u,1u,2u})for(unsigned unknown:{0u,1u}){
                CleanPages p{wc,other,unknown};auto reason=cleanEligibility(mode,p);
                a.push_back(unsigned(reason));
                e.push_back(mode==0?3:mode!=0x400?4:wc&&other==0&&unknown==0?0:5);
            }
        emit(384,a,e);
    }
    {
        // Exhaustively distinguish all reasons, both epoch states, full-clean
        // outcome, final verified reason, and range-clean outcome. Oracle is
        // the operation's ownership contract, not a real CPU cache action.
        V a,e;
        for(unsigned reason=0;reason<8;++reason)for(unsigned initialized=0;initialized<2;++initialized)
            for(unsigned full=0;full<2;++full)for(unsigned verify=0;verify<8;++verify)
                for(unsigned range=0;range<2;++range){
                    Prep p;p.epoch.initialized=initialized;p.fullOk=full;p.rangeOk=range;p.after=CleanReason(verify);
                    append(a,p.run(CleanReason(reason)));
                    if(reason)append(e,{range?2u:3u,reason,0,2});
                    else if(initialized)append(e,{1,0,1,4});
                    else if(!full)append(e,{range?2u:3u,7,0,1,2});
                    else if(!verify)append(e,{0,0,1,1,3});
                    else append(e,{range?2u:3u,verify,0,1,3,2});
                }
        emit(385,a,e);
    }
    {
        // A cache epoch is per retained surface slot. Interleave two slot
        // lifecycles; a refused initialization in one cannot mark the
        // other initialized or make the other do redundant full cleans.
        Prep a,b;b.fullOk=false;b.rangeOk=false;
        V out,expect;
        append(out,a.run(CleanReason::eligible));append(expect,{0,0,1,1,3});
        append(out,b.run(CleanReason::eligible));append(expect,{3,7,0,1,2});
        append(out,a.run(CleanReason::eligible));append(expect,{1,0,1,4});
        b.fullOk=true;b.rangeOk=true;
        append(out,b.run(CleanReason::eligible));append(expect,{0,0,1,1,3});
        append(out,a.run(CleanReason::handoff));append(expect,{2,2,0,2});
        append(out,b.run(CleanReason::eligible));append(expect,{1,0,1,4});
        emit(386,out,expect);
    }
    {
        // The real cachePages helper is called before and after a whole clean.
        // A mixed cache-mode transition must use a range fallback; only a later
        // newly verified whole clean can set initialized again.
        unsigned attr[]{3,3,3};
        auto reason=[&]{
            return cleanEligibility(0x400u,cachePages(3,[](unsigned i){return i;},
                [&](unsigned i,unsigned &v){v=attr[i];return true;},7,3));
        };
        CleanEpoch p;V all;
        for(unsigned phase=0;phase<3;++phase){
            V calls;
            auto r=p.prepare(reason(),[&](bool full){
                calls.push_back(full?1:2);
                if(full&&phase==0)attr[2]=5;
                return true;},
                [&]{calls.push_back(3);return reason();},[&]{calls.push_back(4);});
            append(all,ep(r,p,calls));attr[2]=3;
        }
        emit(387,all,{2,5,0,1,3,2, 0,0,1,1,3, 1,0,1,4});
    }
    {
        // The reason returned from range fallback or refusal remains the
        // ORIGINAL precondition failure, not a false success or 'eligible'.
        Prep p;
        V a,e;
        for(unsigned reason=1;reason<8;++reason){
            append(a,p.run(CleanReason::eligible));append(e,{0,0,1,1,3});
            p.rangeOk=false;
            append(a,p.run(CleanReason(reason)));append(e,{3,reason,0,2});
            p.rangeOk=true;
            append(a,p.run(CleanReason(reason)));append(e,{2,reason,0,2});
        }
        emit(388,a,e);
    }
    {
        // A full backing failure followed by a successful range fallback
        // only covers that scanout; subsequent present of a different range
        // must attempt a new whole-backing clean before barrier reuse.
        Prep p;V a;
        p.fullOk=false;
        append(a,p.run(CleanReason::eligible));
        append(a,p.run(CleanReason::eligible));
        p.fullOk=true;
        append(a,p.run(CleanReason::eligible));
        append(a,p.run(CleanReason::eligible));
        emit(389,a,{2,7,0,1,2, 2,7,0,1,2, 0,0,1,1,3, 1,0,1,4});
    }
    {
        // Construct a consistent near-saturated histogram, not a giant
        // allocation. A saturated bucket does not corrupt n/sum/max;
        // accepted samples still update n and saturate the accumulated sum.
        sm8750dpu::Hist h;
        // UINT32_MAX prior zero-duration samples + one very large
        // interval. The histogram totals/buckets agree; no synthetic
        // max/sum contradiction is needed to exercise saturating addition.
        constexpr uint64_t large=UINT64_MAX-701;
        h.b[0]=UINT32_MAX;h.b[200]=1;h.n=uint64_t(UINT32_MAX)+1;
        h.sumUs=large;h.maxUs=large;
        h.add(10);V a{h.b[0],h.n,h.sumUs,h.maxUs};
        h.add(1000);append(a,{h.b[3],h.n,h.sumUs,h.maxUs});
        h.add(50000);append(a,{h.b[199],h.n,h.sumUs,h.maxUs});
        emit(390,a,{UINT32_MAX,uint64_t(UINT32_MAX)+1,large,large,
             1,uint64_t(UINT32_MAX)+2,UINT64_MAX,large,
             1,uint64_t(UINT32_MAX)+3,UINT64_MAX,large});
    }
}
int main(){
    backlight();gop();cache();
    return fails?1:0;
}
