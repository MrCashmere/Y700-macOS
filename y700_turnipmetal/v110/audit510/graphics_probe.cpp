// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Ordinary CPU-side frontend helpers only. No IOKit/CoreFoundation, real GPU or compiler IPC.
#include "RenderStateCache.h"
#include "SurfaceImportCache.h"
#include "QueuePriority.h"
#include "OopCompilerHelpers.h"
#include "RenderWorkerScheduling.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <memory>
#include <numeric>
#include <string>
#include <vector>
using V=std::vector<uint64_t>;
static void print(const V &v) {
    std::cout << "[";
    for (size_t i=0;i<v.size();++i){if(i)std::cout<<",";std::cout<<v[i];}
    std::cout<<"]";
}
static void round(int id,const V &a,const V &e) {
    std::cout<<id<<"\t";print(a);std::cout<<"\t";print(e);std::cout<<"\n";
}
static void add(V &v,const std::vector<int>&a){for(auto n:a)v.push_back(n);}
static uint32_t get32(const std::vector<uint8_t>&data,size_t o){
    if(o+4>data.size())return UINT32_MAX;
    return uint32_t(data[o])|(uint32_t(data[o+1])<<8)|(uint32_t(data[o+2])<<16)|(uint32_t(data[o+3])<<24);
}
static void byteadd(V &a,const std::vector<uint8_t>&p){for(auto n:p)a.push_back(n);}
static NBFunctionConstantInput input(bool named,uint64_t ix,const char*name,uint64_t type,uint64_t len,unsigned seed){
    NBFunctionConstantInput v={named,ix,name,type,len,{}};
    for(size_t i=0;i<sizeof(v.bytes);++i)v.bytes[i]=static_cast<uint8_t>(seed+i);
    return v;
}
static void resolved(V &a,const std::vector<NBCompilerFunctionConstant>&v){
    a.push_back(v.size());
    for(const auto &c:v){
        a.insert(a.end(),{c.index,c.dataType,c.length});
        for(size_t i=0;i<sizeof(c.bytes);++i)a.push_back(c.bytes[i]);
    }
}
static V constant(uint64_t ix,uint64_t type,uint64_t len,unsigned seed){
    V a={ix,type,len};
    for(size_t i=0;i<16;++i)a.push_back(i<len?uint8_t(seed+i):0);
    return a;
}
static void concat(V &a,const V &b){a.insert(a.end(),b.begin(),b.end());}
static void render(){
    // Interleaved realistic draws: independent per-encoder state; not a renderer simulation.
    {RenderStateCache l,r;int p=0;round(431,{l.updatePipeline(&p),r.updatePipeline(&p),l.updatePipeline(&p),r.updatePipeline(&p)},{1,1,0,0});}
    {RenderStateCache c;int p=0; round(432,{c.updatePipeline(&p),c.updateDepthStencil(&p),c.updatePipeline(nullptr),c.updateDepthStencil(&p),c.updateDepthStencil(nullptr),c.updatePipeline(nullptr)},{1,1,1,0,1,0});}
    {RenderStateCache c; V a,e; double v[]={3,9,1904,3040,0,1};uint64_t s[]={1,2,1900,3030};
      for(int t=0;t<8;++t){a.push_back(c.updateViewport(v));a.push_back(c.updateScissor(s)); c.invalidateViewport();a.push_back(c.updateScissor(s));e.insert(e.end(),{1,uint64_t(t==0),0});}
      round(433,a,e);}
    {RenderStateCache c; V a,e; double v[]={0,0,1,1,0,1};uint64_t s[]={0,0,12,13};for(int t=0;t<8;++t){a.push_back(c.updateViewport(v));a.push_back(c.updateScissor(s));c.invalidateScissor();a.push_back(c.updateViewport(v));e.insert(e.end(),{uint64_t(t==0),1,0});}round(434,a,e);}
    {RenderStateCache c; V a,e; for(uint64_t f=0;f<2;++f)for(uint64_t w=0;w<2;++w)for(uint64_t m=0;m<3;++m){
      c.updateCullMode(m);c.updateWinding(w);c.updateFillMode(f); c.updateCullMode(7);c.updateWinding(7);c.updateFillMode(7);
      a.insert(a.end(),{c.cullMode,c.frontFacingWinding,c.triangleFillMode,c.updateCullMode(m),c.updateWinding(w),c.updateFillMode(f)});
      e.insert(e.end(),{m,w,f,0,0,0});}round(435,a,e);}
    {RenderStateCache c; V a,e; uint64_t s[]={0,1,2,3};
      for(unsigned i=0;i<4;++i){c.updateScissor(s);s[i]+=10;a.push_back(c.updateScissor(s));a.push_back(c.updateScissor(s));e.insert(e.end(),{1,0});}
      round(436,a,e);}
    {RenderStateCache c; V a,e; float color[]={0.1f,0.2f,0.3f,0.4f};for(unsigned i=0;i<4;++i){c.updateBlendColor(color);color[i]+=0.125f;a.push_back(c.updateBlendColor(color));a.push_back(c.updateBlendColor(color)); e.insert(e.end(),{1,0});}round(437,a,e);}
    {RenderStateCache c;float d[]={1,2,3};V a,e;for(unsigned i=0;i<3;++i){c.updateDepthBias(d[0],d[1],d[2]);d[i]+=0.25f;a.push_back(c.updateDepthBias(d[0],d[1],d[2]));a.push_back(c.updateDepthBias(d[0],d[1],d[2]));e.insert(e.end(),{1,0});}
     round(438,a,e);}
    {RenderStateCache c;uint32_t front=5,back=23;round(439,{c.updateStencilReference(front,back),c.updateStencilReference(back,front),c.updateStencilReference(back,front),c.updateStencilReference(front,front),c.updateStencilReference(front,back)},{1,1,0,1,1});}
    {RenderStateCache c; int p=0,ds=0;double v[]={0,0,1904,3040,0,1};uint64_t s[]={0,0,1904,3040};float col[]={1,0,1,1};
     c.updatePipeline(&p);c.updateDepthStencil(&ds);c.updateViewport(v);c.updateScissor(s);c.updateBlendColor(col);c.updateDepthBias(1,2,3);c.updateStencilReference(1,2);
     c.invalidateViewport();c.invalidateScissor();round(440,{c.updatePipeline(&p),c.updateDepthStencil(&ds),c.updateViewport(v),c.updateScissor(s),c.updateBlendColor(col),c.updateDepthBias(1,2,3),c.updateStencilReference(1,2)},{0,0,1,1,0,0,0});}
}
struct S {int retains=1;};
using C=SurfaceImportCache<int,S*>;
static int rc(S*s){return s->retains;}
static V keys(const C&c){V a;c.forEach([&](auto const&k,auto const&e){a.insert(a.end(),{k.identity,k.address,k.bytes,uint64_t(e.buffer),e.orphanSinceUs});});return a;}
static void surface(){
    {C c;S s;std::vector<int>g; c.touch({1,100,8},1,&s,g);c.touch({2,100,8},2,&s,g);round(441,keys(c),{1,100,8,1,0,2,100,8,2,0});}
    {C c;S s;std::vector<int>g;c.touch({1,100,8},1,&s,g);c.touch({1,200,8},2,&s,g);round(442,keys(c),{1,100,8,1,0,1,200,8,2,0});}
    {C c;S s;std::vector<int>g;c.touch({1,100,8},1,&s,g);c.touch({1,100,16},2,&s,g);round(443,keys(c),{1,100,8,1,0,1,100,16,2,0});}
    {C c;S s;std::vector<int>g;c.touch({1,100,8},1,&s,g);c.prune(100,40,false,rc,g);
      c.prune(90,40,false,rc,g);V a=keys(c);a.push_back(g.size());
      c.prune(139,40,false,rc,g);a.push_back(c.size());
      c.prune(140,40,false,rc,g);a.push_back(c.size());add(a,g);
      round(444,a,{1,100,8,1,100,0,1,0,1});}
    {C c;S oldS,newS;oldS.retains=1;newS.retains=3;std::vector<int>g;
      c.touch({1,100,8},5,&oldS,g);c.prune(100,40,false,rc,g);c.touch({1,100,8},6,&newS,g);
      c.prune(200,40,false,rc,g);V a=keys(c);add(a,g);
      round(445,a,{1,100,8,6,0,5});}
    {C c;S live,orphan;live.retains=2;std::vector<int>g; c.touch({1,100,50},1,&orphan,g);c.touch({2,100,1},2,&orphan,g);c.touch({3,100,1000},3,&live,g);
      c.prune(1,100,false,rc,g,0,0);V a=keys(c);add(a,g);
      round(446,a,{3,100,1000,3,0,1,2});}
    {C c;S s;std::vector<int>g;c.touch({3,100,31},3,&s,g);c.prune(10,1000,false,rc,g);c.touch({1,100,1},1,&s,g);c.touch({2,100,1},2,&s,g);
      c.prune(11,1000,false,rc,g,32,2);V a=keys(c);add(a,g);
      round(447,a,{1,100,1,1,11,2,100,1,2,11,3});}
    {C c;S s;std::vector<int>g;c.touch({3,100,4},3,&s,g);c.touch({1,100,4},1,&s,g);c.touch({2,100,4},2,&s,g);
      c.prune(10,1000,false,rc,g,8,20);V a=keys(c);add(a,g);
      round(448,a,{2,100,4,2,10,3,100,4,3,10,1});}
    {C c;S s;std::vector<int>g={7,8};c.touch({1,100,4},1,&s,g);c.touch({2,100,5},2,&s,g);c.touch({1,100,4},9,&s,g);
      int calls=0;c.prune(2,100,true,[&](S*){++calls;return 3;},g);
      V a={uint64_t(c.size()),uint64_t(calls)};add(a,g);round(449,a,{0,0,7,8,1,9,2});}
    {C c;S s;std::vector<int>g;c.touch({1,100,8},1,&s,g);c.prune(10,40,false,rc,g);s.retains=2;
      c.prune(49,40,false,rc,g);s.retains=1;c.prune(50,40,false,rc,g);V a=keys(c);c.prune(89,40,false,rc,g);a.push_back(c.size());c.prune(90,40,false,rc,g);a.push_back(c.size());add(a,g);
      round(450,a,{1,100,8,1,50,1,0,1});}
}
static V priority(const NBQueuePriorities&c){auto r=c.aggregate();return {r.foreground,r.background};}
static void queue(){
    {NBQueuePriorities c;c.add({5,1});c.add({1,5});c.add({2,0});round(451,priority(c),{5,5});}
    {NBQueuePriorities c;c.add({4,4});c.add({4,4});c.add({2,2});c.remove({4,4});V a=priority(c);c.remove({4,4});concat(a,priority(c));round(452,a,{4,4,2,2});}
    {NBQueuePriorities c; c.add({0,3});c.add({2,5});V a=priority(c);c.remove({0,3});concat(a,priority(c));c.remove({2,5});concat(a,priority(c));round(453,a,{0,5,2,5,1,3});}
    {NBQueuePriorities c; c.add({1,3});c.add({4,0});V a=priority(c);c.remove({4,0});c.add({2,5});concat(a,priority(c));c.remove({2,5});c.add({4,0});concat(a,priority(c));round(454,a,{4,0,1,5,4,0});}
    {NBQueuePriorities c; V a,e;std::array<uint32_t,5> fg={5,4,0,1,2};std::array<uint32_t,6>bg={5,4,0,1,2,3};
      for(size_t i=0;i<fg.size();++i)for(size_t j=0;j<fg.size();++j)for(size_t k=0;k<bg.size();++k){
      NBQueuePriorities t;t.add({fg[i],bg[k]});t.add({fg[j],3});concat(a,priority(t));e.insert(e.end(),{fg[std::min(i,j)],bg[k]});}
      round(455,a,e);}
}
struct MockHost {
    using Thread=int;using Policy=int;static int self, captures, captureOK, ref;
    static V releaseLog, applyLog; static std::array<bool,12> live, succeed;
    static Thread current(){return self;}
    static bool alive(Thread t){return live.at(t);}
    static void release(Thread t){releaseLog.push_back(t);}
    static bool apply(Thread t,Policy p){applyLog.insert(applyLog.end(),{uint64_t(t),uint64_t(p)});return succeed.at(t);}
    static bool capture(int r,Policy&p){++captures;ref=r;if(!captureOK)return false;p=r+100;return true;}
    static void reset(){self=0;captures=0;captureOK=1;ref=0;releaseLog.clear();applyLog.clear();live.fill(true);succeed.fill(true);}
};
int MockHost::self,MockHost::captures,MockHost::captureOK,MockHost::ref;V MockHost::releaseLog,MockHost::applyLog;
std::array<bool,12>MockHost::live,MockHost::succeed;
using W=render_scheduling::Workers<MockHost,3>;
static void worker(){
    {MockHost::reset();W w;MockHost::self=1;w.add();MockHost::self=2;w.add();V a={MockHost::applyLog.size()};w.adopt(9);concat(a,MockHost::applyLog);a.push_back(MockHost::captures);w.adopt(10);a.push_back(MockHost::captures);round(456,a,{0,1,109,2,109,1,1});}
    {MockHost::reset(); W w;MockHost::self=1;w.add();w.add();w.adopt(8);V a=MockHost::releaseLog;concat(a,MockHost::applyLog);round(457,a,{1,1,108});}
    {MockHost::reset();W w;MockHost::self=1;w.add();w.adopt(8);MockHost::self=2;w.add();round(458,MockHost::applyLog,{1,108,2,108});}
    {MockHost::reset();W w;MockHost::self=1;w.add();MockHost::self=2;w.add();MockHost::captureOK=0;w.adopt(8);V a={MockHost::applyLog.size()};MockHost::captureOK=1;w.adopt(9);a.push_back(MockHost::captures);concat(a,MockHost::applyLog);round(459,a,{0,2,1,109,2,109});}
    {MockHost::reset();W w;MockHost::self=1;w.add();MockHost::self=2;w.add();MockHost::succeed[1]=false;w.adopt(8);MockHost::succeed[1]=true;w.adopt(9);V a={uint64_t(MockHost::captures)};concat(a,MockHost::applyLog);round(460,a,{1,1,108,2,108,1,108});}
    {MockHost::reset();W w;for(int i=1;i<=4;++i){MockHost::self=i;w.add();}MockHost::live[2]=false;MockHost::self=5;w.add();w.adopt(5);V a=MockHost::releaseLog;concat(a,MockHost::applyLog);round(461,a,{4,2,1,105,5,105,3,105});}
}
static void compiler(){
    {V a;std::vector<NBCompilerFunctionConstant> v;std::string err;
      auto d=std::vector<NBFunctionConstantDecl>{{"third",41,true},{"first",5,true},{"second",19,true}};
      std::sort(d.begin(),d.end(),[](auto&x,auto&y){return x.index<y.index;});V e;
      do{
       a.push_back(nbResolveStitchedConstants(d,true,{input(false,19,"",4,2,30),input(true,0,"first",3,4,10),input(false,41,"",6,16,80)},&v,&err));resolved(a,v);
       e.insert(e.end(),{1,3});concat(e,constant(5,3,4,10));concat(e,constant(19,4,2,30));concat(e,constant(41,6,16,80));
      }while(std::next_permutation(d.begin(),d.end(),[](auto &x,auto &y){return x.index<y.index;}));
      round(462,a,e);}
    {V a,e;std::vector<NBCompilerFunctionConstant>v;std::string err;
      a.push_back(nbResolveStitchedConstants({{"sameA",3,true},{"sameB",3,true}},true,{input(true,0,"sameA",3,4,11),input(true,0,"sameB",3,4,11)},&v,&err));resolved(a,v);
      e={1,1};concat(e,constant(3,3,4,11));round(463,a,e);}
    {V a,e;std::vector<NBCompilerFunctionConstant>v;std::string err;
      auto d=std::vector<NBFunctionConstantDecl>{{"same",3,true}};
      for(bool reverse:{false,true}){ std::vector<NBFunctionConstantInput> in={input(true,0,"same",3,4,100),input(false,3,"",3,4,20)};if(reverse)std::reverse(in.begin(),in.end());
      a.push_back(nbResolveStitchedConstants(d,true,in,&v,&err));resolved(a,v);
      e.insert(e.end(),{1,1});concat(e,constant(3,3,4,20));}
      round(464,a,e);}
    {V a,e;std::vector<NBCompilerFunctionConstant>v;std::string err;
      for(size_t len=1;len<=16;++len){
      a.push_back(nbResolveStitchedConstants({{"a",65535,true}},true,{input(false,65535,"",3,len,90)},&v,&err));resolved(a,v);
      e.insert(e.end(),{1,1});concat(e,constant(65535,3,len,90));}
      round(465,a,e);}
    {V a,e;std::vector<NBCompilerFunctionConstant>v;std::string err;
      nbResolveStitchedConstants({{"previous",1,true}},true,{input(false,1,"",3,4,10)},&v,&err);
      a.push_back(nbResolveStitchedConstants({{"first",1,true},{"required",2,true}},true,{input(false,1,"",3,4,10)},&v,&err));a.push_back(v.size());
      a.push_back(err.find("required")!=std::string::npos);
      a.push_back(nbResolveStitchedConstants({{"other",4,true}},true,{input(false,4,"",3,2,30)},&v,&err));resolved(a,v);
      e={0,0,1,1,1};concat(e,constant(4,3,2,30));round(466,a,e);}
    {std::vector<NBCompilerFunctionConstant>v;std::string err;std::vector<uint8_t>b;V a,e;
      a.push_back(nbResolveStitchedConstants({{"a",260,true},{"b",2,true}},true,{input(false,260,"",6,3,240),input(false,2,"",53,1,1)},&v,&err));
      a.push_back(nbSerializeFunctionConstants(v.data(),v.size(),&b));byteadd(a,b);
      e={1,1,2,0,0,0,2,0,53,1,4,1,6,240,241,242};round(467,a,e);}
    {std::vector<uint8_t>b={99,100};NBCompilerFunctionConstant c[2]={{1,3,4,{1,2,3,4}},{2,3,0,{}}};V a={uint64_t(nbSerializeFunctionConstants(c,2,&b)),b.size()};
      c[1].length=1;c[1].bytes[0]=9;a.push_back(nbSerializeFunctionConstants(c,2,&b));byteadd(a,b);
      round(468,a,{0,0,1,2,0,0,0,1,0,3,1,2,3,4,2,0,3,9});}
    {std::vector<uint8_t>b={3,0,0,0,7,8},bc={9,8,7,6,5},req;V a,e;
      for(const char *name:{"frag","fragment_long"}){
      a.push_back(nbBuildSpecializedFunctionRequest("frag",bc.data(),bc.size(),b.data(),b.size(),name,&req));
      for(size_t p:{0x58,0x60,0x64,0x08,0x0c,0xa8,0xac})a.push_back(get32(req,p));
      a.push_back(req.size());for(size_t i=0x128;i<req.size();++i)a.push_back(req[i]);}
      e={1,296,301,5,306,6,0,0,312,'f','r','a','g',0,9,8,7,6,5,3,0,0,0,7,8};
      concat(e,{1,296,301,5,306,6,312,14,326,'f','r','a','g',0,9,8,7,6,5,3,0,0,0,7,8,'f','r','a','g','m','e','n','t','_','l','o','n','g',0});
      round(469,a,e);}
    {V a,e;for(unsigned major:{2u,3u,4u})for(unsigned minor:{0u,1u,3u})for(bool ios:{false,true}){
      std::string s=nbLanguageStandard(major,minor,ios);std::string expected=(major==2?(ios?"-std=ios-metal2.":"-std=macos-metal2."):(major==3?"-std=metal3.":"-std=metal4."))+std::to_string(minor);
      for(char c:s){a.push_back(uint8_t(c));}a.push_back(0);for(char c:expected){e.push_back(uint8_t(c));}e.push_back(0);}
      round(470,a,e);}
}
int main(){render();surface();queue();worker();compiler();}
