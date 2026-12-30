// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Host-only tests of the actual FC8 userspace synchronization headers and shader ABI.
#include <algorithm>
#include <array>
#include <atomic>
#include <barrier>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#include "driver/Notifications.h"
#include "driver/Retirement.h"
#include "shader_abi.h"
#include "sampler.inc"
using namespace std::chrono_literals;
static uint64_t count, bad;
static void ck(bool b) { ++count; if(!b) ++bad; }
static bool until(const std::function<bool()> &p) {
  const auto limit=std::chrono::steady_clock::now()+3s;
  while(!p()) { if(std::chrono::steady_clock::now()>=limit) return false; std::this_thread::yield(); }
  return true;
}
struct Signal { uint64_t value=0; };
struct Machine {
  std::mutex lock; std::condition_variable changed;
  std::atomic<int> threads=0,sleeps=0,alarms=0,rings=0;
  bool failAlarm=false, holdSleep=false;
  std::atomic<bool> sleepEntered=false;
};
struct Kernel {
  using Event=std::shared_ptr<Signal>; using Alarm=Event;
  static constexpr size_t mostPoints=2;
  Machine*m;
  uint64_t value(const Event&e) const {std::lock_guard g(m->lock);return e->value;}
  Alarm makeAlarm() const {++m->alarms;return m->failAlarm?Alarm{}:std::make_shared<Signal>();}
  void signal(const Event&e,uint64_t v)const{{std::lock_guard g(m->lock);e->value=std::max(e->value,v);}m->changed.notify_all();}
  void ring(const Alarm&e,uint64_t v)const{++m->rings;signal(e,v);}
  void start(std::function<void()> f)const{++m->threads;std::thread(std::move(f)).detach();}
  template<class P> bool sleep(const P&points,const Alarm&a,uint64_t rung)const{
    std::unique_lock g(m->lock);++m->sleeps;m->sleepEntered=true;m->changed.notify_all();
    m->changed.wait(g,[&]{return !m->holdSleep;});
    m->changed.wait(g,[&]{return a->value>=rung||std::ranges::any_of(points,[](const auto&p){return p.event->value>=p.value;});});return true;
  }
};
// Notifications expects process-lifetime ownership. These instances intentionally stay alive
// until this test process exits, exactly like its upstream fake kernel fixture.
struct Listeners {
  Machine m; Kernel k{&m};Notifications<Kernel> n{k};std::vector<Kernel::Event> e;
  std::mutex l;std::vector<int> heard;std::atomic<int> calls=0;
  explicit Listeners(int n){while(n--)e.push_back(std::make_shared<Signal>());}
  void note(int id){std::lock_guard g(l);heard.push_back(id);++calls;}
  bool add(size_t i,uint64_t value,int id){return n.add(e[i],value,[=,this]{note(id);});}
  std::vector<int> snapshot(){std::lock_guard g(l);return heard;}
};
static Listeners& ns(int n=1){return *new Listeners(n);}
static void n131(){auto&q=ns(); auto owner=std::this_thread::get_id();for(uint64_t final:{0ull,1ull,0xffffffffull,0x100000000ull,0xffffffffffffffffull}){q.k.signal(q.e[0],final);for(uint64_t v:{0ull,1ull,0xffffffffull,0x100000000ull,0xffffffffffffffffull})if(v<=final){bool called=false,local=false;ck(q.n.add(q.e[0],v,[&]{called=true;local=std::this_thread::get_id()==owner;}));ck(called&&local&&q.m.threads==0);}}}
static void n132(){for(int tries=1;tries<=12;++tries){auto&q=ns();q.m.failAlarm=true;for(int i=0;i<tries;++i)ck(!q.add(0,1,i));ck(q.calls==0&&q.m.threads==0&&q.m.alarms==tries);q.m.failAlarm=false;ck(q.add(0,1,404));q.k.signal(q.e[0],1);ck(until([&]{return q.calls==1;}));ck(q.snapshot()==std::vector{404});}}
static void n133(){for(int n:{2,9,64,257}){auto&q=ns();for(int i=0;i<n;++i)ck(q.add(0,10,i));ck(q.calls==0);q.k.signal(q.e[0],10);ck(until([&]{return q.calls==n;}));auto got=q.snapshot();for(int i=0;i<n;++i)ck(got.size()==size_t(n)&&got[i]==i);}}
static void n134(){for(int producers:{2,4,8}){auto&q=ns();std::barrier gate(producers);std::vector<std::thread> t;std::atomic<int> failed=0;for(int p=0;p<producers;++p)t.emplace_back([&,p]{gate.arrive_and_wait();for(int i=0;i<64;++i)if(!q.add(0,1+i,p*64+i))++failed;});for(auto&x:t)x.join();ck(!failed);for(int value=1;value<=64;++value){q.k.signal(q.e[0],value);ck(until([&]{return q.calls==value*producers;}));auto got=q.snapshot();std::set<int> expected;for(int p=0;p<producers;++p)for(int i=0;i<value;++i)expected.insert(p*64+i);ck(std::set<int>(got.begin(),got.end())==expected&&got.size()==expected.size());}}}
static void n135(){for(int n:{2,4,16}){auto&q=ns();auto ok=std::make_shared<std::atomic<int>>(0);auto chain=std::make_shared<std::function<void(int)>>();std::weak_ptr<std::function<void(int)>> weak=chain;*chain=[&q,ok,n,weak](int i){q.note(i);if(i<n-1){auto strong=weak.lock();if(strong&&q.n.add(q.e[0],i+2,[strong,i]{(*strong)(i+1);}))++*ok;}};ck(q.n.add(q.e[0],1,[chain]{(*chain)(0);}));for(int i=1;i<=n;++i){q.k.signal(q.e[0],i);ck(until([&]{return q.calls==i;}));if(i<n)ck(until([&]{return *ok==i;}));}auto h=q.snapshot();for(int i=0;i<n;++i)ck(h.size()==size_t(n)&&h[i]==i);}}
static void n136(){for(int i=0;i<24;++i){auto&q=ns();{std::lock_guard g(q.m.lock);q.m.holdSleep=true;}ck(q.add(0,100+i,17));ck(until([&]{return q.m.sleepEntered.load();}));q.k.signal(q.e[0],100+i);ck(q.calls==0);{std::lock_guard g(q.m.lock);q.m.holdSleep=false;}q.m.changed.notify_all();ck(until([&]{return q.calls==1;}));ck(q.snapshot()==std::vector{17});}}
static void n137(){for(int i=0;i<16;++i){auto&q=ns();auto owned=std::make_shared<int>(i);std::weak_ptr<int> weak=owned;auto seen=std::make_shared<std::atomic<int>>(-1);ck(q.n.add(q.e[0],i+1,[owned,seen]{*seen=*owned;}));owned.reset();ck(!weak.expired());q.k.signal(q.e[0],i+1);ck(until([&]{return weak.expired();}));ck(*seen==i);}}
static void n138(){for(int i=0;i<12;++i){auto&q=ns(3);auto entered=std::make_shared<std::atomic<bool>>(false),release=std::make_shared<std::atomic<bool>>(false),done=std::make_shared<std::atomic<bool>>(false);ck(q.n.add(q.e[0],1,[entered,release,done]{*entered=true;while(!release->load())std::this_thread::yield();*done=true;}));ck(q.add(1,2,21));ck(q.add(2,1,22));ck(q.m.threads==2);q.k.signal(q.e[0],1);ck(until([&]{return entered->load();}));q.k.signal(q.e[2],1);ck(until([&]{return q.calls==1;}));ck(q.snapshot()==std::vector{22});*release=true;ck(until([&]{return done->load();}));q.k.signal(q.e[1],2);ck(until([&]{return q.calls==2;}));}}
static void n139(){for(int n:{2,9,64}){auto&q=ns();ck(q.add(0,1,0));ck(until([&]{return q.m.sleepEntered.load();}));auto rings=q.m.rings.load();for(int i=1;i<n;++i)ck(q.add(0,i+1,i));ck(q.m.rings==rings&&q.calls==0);q.k.signal(q.e[0],n);ck(until([&]{return q.calls==n;}));auto got=q.snapshot();for(int i=0;i<n;++i)ck(got.size()==size_t(n)&&got[i]==i);}}
static void n140(){for(int i=0;i<12;++i){auto&q=ns();std::weak_ptr<Signal> weak=q.e[0];ck(q.add(0,7,i));q.e[0].reset();auto signal=weak.lock();ck(bool(signal));if(!signal)continue;q.k.signal(signal,7);signal.reset();ck(until([&]{return q.calls==1&&weak.expired();}));ck(q.snapshot()==std::vector{i});}}
struct Clock {
  std::mutex m;std::condition_variable cv;uint64_t completed=0;bool lost=false,stop=false;std::atomic<int> entered=0;
  void reach(uint64_t c){{std::lock_guard g(m);completed=c;}cv.notify_all();}
};
struct Timeline {
  Clock*c;
  uint64_t completed() const {std::lock_guard g(c->m);return c->completed;}
  bool lost()const{std::lock_guard g(c->m);return c->lost;}
  void wait(uint64_t n)const{std::unique_lock g(c->m);++c->entered;c->cv.wait(g,[&]{return c->completed>=n||c->lost;});}
  void sleep(uint64_t n)const{std::unique_lock g(c->m);c->cv.wait(g,[&]{return c->completed>=n||c->lost||c->stop;});}
  void ring()const{{std::lock_guard g(c->m);c->stop=true;}c->cv.notify_all();}
};
struct Work{uint64_t value=0;std::function<void()> fn;void finish(const Timeline&){fn();}};
struct Queue {
  Clock c;Retirement<Timeline,Work> r{Timeline{&c}};std::mutex m;std::vector<int> done;
  Work w(uint64_t v,int id,std::function<void()> fn=[] {}){return {v,[this,id,fn]{ {std::lock_guard g(m);done.push_back(id);} fn();}};}
  std::vector<int> snapshot(){std::lock_guard g(m);return done;}
};
static void r141(){for(int n=1;n<=64;n*=2){Queue q;std::vector<Work> b;for(int i=0;i<n;++i)b.push_back(q.w(0,i));b.push_back(q.w(1,n));q.r.push(std::move(b));q.r.finishDone();auto h=q.snapshot();ck(h.size()==size_t(n));for(int i=0;i<n;++i)ck(h.size()==size_t(n)&&h[i]==i);q.c.reach(1);q.r.finishDone();ck(q.snapshot().size()==size_t(n+1));}}
static void r142(){for(int n:{1,3,16}){Queue q;q.c.reach(n);std::atomic<bool> started=false,returned=false;std::thread waiter([&]{started=true;q.r.wait(n);returned=true;});ck(until([&]{return started.load();}));if(n>1)q.r.push({q.w(n-1,1)});std::this_thread::sleep_for(5ms);ck(!returned);q.r.push({q.w(n,2)});waiter.join();ck(returned&&q.snapshot().back()==2);}}
static void r143(){for(int bits=0;bits<128;++bits){Queue q;std::vector<Work> batch;std::vector<uint64_t> effective;uint64_t latest=0;for(int i=0;i<7;++i){uint64_t v=bits&(1<<i)?0:++latest;effective.push_back(latest);batch.push_back(q.w(v,i));if(i==1||i==4||i==6){q.r.push(std::move(batch));batch={};}}q.c.reach(latest);for(uint64_t value=0;value<=latest;++value){q.r.wait(value);std::vector<int> expect;for(int i=0;i<7;++i)if(effective[i]<=value)expect.push_back(i);ck(q.snapshot()==expect);}}}
static void r144(){for(int n:{2,8,64}){Queue q;for(int i=1;i<=n;++i)q.r.push({q.w(i,i)});q.c.reach(n);std::barrier gate(9);std::vector<std::thread> t;for(int p=0;p<8;++p)t.emplace_back([&]{gate.arrive_and_wait();q.r.finishDone();});gate.arrive_and_wait();for(auto&x:t)x.join();auto h=q.snapshot();ck(h.size()==size_t(n));for(int i=1;i<=n;++i)ck(h.size()==size_t(n)&&h[i-1]==i);}}
static void r145(){for(int n:{2,8,64}){Queue q;std::function<void(int)> chain;chain=[&](int i){if(i<n)q.r.push({q.w(i+1,i+1,[&,i]{chain(i+1);})});};q.r.push({q.w(1,1,[&]{chain(1);})});q.c.reach(n);q.r.finishDone();auto h=q.snapshot();ck(h.size()==size_t(n));for(int i=1;i<=n;++i)ck(h.size()==size_t(n)&&h[i-1]==i);}}
static void r146(){for(int n:{2,7,16}){Queue q;std::atomic<bool> occupied=false,release=false;for(int i=1;i<=n;++i)q.r.push({q.w(i,i,i==n?std::function<void()>([&]{occupied=true;while(!release.load())std::this_thread::yield();}):std::function<void()>([]{}) )});q.c.reach(n);std::thread worker([&]{q.r.finishDone();});ck(until([&]{return occupied.load();}));std::atomic<int> returned=0;std::vector<std::thread> w;for(int i=1;i<n;++i)w.emplace_back([&,i]{q.r.wait(i);++returned;});ck(until([&]{return returned==n-1;}));release=true;for(auto&x:w)x.join();worker.join();ck(q.snapshot().size()==size_t(n));}}
static void a147(){for(uint32_t off:{0u,16u,32u,1024u,16368u,32752u})for(uint32_t w:{1u,2u,7u,16u,32u,64u,128u})for(uint32_t h:{1u,2u,7u,16u,32u,64u,128u}){uint32_t result=shader::imageblockPlace(off,w,h);ck((result%2048)*16==off&&((result/2048)%1024)+1==w&&(result/2097152)+1==h);}}
static void a148(){using shader::Stage;std::array stages={Stage::Vertex,Stage::Fragment,Stage::Compute,Stage::Object,Stage::Mesh};for(auto stage:stages){const std::array<uint32_t,5> recorded{0,8,0,0,0},buffered{24,16,16,16,16};auto i=unsigned(stage);ck(shader::recordAddressOffset(stage)==recorded[i]);ck(shader::bufferTableOffset(stage)==buffered[i]);ck(shader::recordAddressOffset(stage)+8<=shader::pushConstantBytes(false));ck(shader::bufferTableOffset(stage)+8<=shader::pushConstantBytes(true));}ck(shader::pushConstantBytes(false)==2*sizeof(uint64_t));ck(shader::pushConstantBytes(true)==40+2*sizeof(uint64_t)+2*sizeof(uint32_t));}
static void a149(){for(unsigned seed=0;seed<512;++seed){shader::CompileKey k{};std::array<unsigned,8> v;for(unsigned i=0;i<8;++i){v[i]=((seed>>(i%9))+i*17)%6;k.setColorCode((i*3)%8,shader::ColorCode(v[i]));}uint32_t word=0;for(unsigned i=0;i<8;++i){unsigned att=(i*3)%8;ck(unsigned(k.colorCode(att))==v[i]);word+=v[i]*(1u<<(3*att));}ck(k.colorCodes==word);}}
static void a150(){static_assert(sizeof(shader::SamplerState)==24&&offsetof(shader::SamplerState,lodMin)==12&&offsetof(shader::SamplerState,lodMax)==16&&offsetof(shader::SamplerState,lodBias)==20);for(int base=0;base<64;++base){shader::SamplerState key{};key.minFilter=base&1;key.magFilter=(base>>1)&1;key.maxAnisotropy=(base%16)+1;key.lodMax=(base%5)+1;for(int field:{0,1,2}){shader::SamplerState a=key,b=key;float shader::SamplerState::*member=field==0?&shader::SamplerState::lodMin:field==1?&shader::SamplerState::lodMax:&shader::SamplerState::lodBias;a.*member=0.f;b.*member=-0.f;ck(a==b);ck(SamplerHash{}(a)==SamplerHash{}(b));ck(SamplerHash{}(a)==_mesa_hash_data(&a,sizeof a));std::unordered_map<shader::SamplerState,int,SamplerHash> map;map[a]=4;auto found=map.find(b);ck(found!=map.end()&&found->second==4);}key.lodMin=0.25f+float(base%7);key.lodBias=base%2?-0.5f:0.5f;ck(SamplerHash{}(key)==_mesa_hash_data(&key,sizeof key));}}
int main(int argc,char**argv){if(argc!=2)return 2;int id=std::atoi(argv[1]);switch(id){case 131:n131();break;case 132:n132();break;case 133:n133();break;case 134:n134();break;case 135:n135();break;case 136:n136();break;case 137:n137();break;case 138:n138();break;case 139:n139();break;case 140:n140();break;case 141:r141();break;case 142:r142();break;case 143:r143();break;case 144:r144();break;case 145:r145();break;case 146:r146();break;case 147:a147();break;case 148:a148();break;case 149:a149();break;case 150:a150();break;default:return 2;}std::cout<<id<<" "<<count<<" "<<bad<<std::endl;return bad?1:0;}
