// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Actual translator methods / sampler-tail block included from the pin at compile time.
// LLVM object and NIR builder boundary only; event order and parser output, not GPU memory ordering.
#include <array>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
enum nir_variable_mode {nir_var_mem_global=1,nir_var_mem_shared=2,nir_var_mem_ssbo=4,private_memory=8};
enum nir_memory_semantics {NIR_MEMORY_RELEASE=1,NIR_MEMORY_ACQUIRE=2};
enum Scope {SCOPE_NONE,SCOPE_DEVICE,SCOPE_WORKGROUP};
struct Event {Scope execution_scope,memory_scope;int memory_semantics,memory_modes;bool operator==(const Event&)const=default;};
struct nir_builder{std::vector<Event> log;};
#define nir_barrier(b, ...) (b)->log.push_back(Event{__VA_ARGS__})
struct Value {int result;};
using Refusal=std::runtime_error;
struct nir_deref_instr {};
namespace llvm {
enum class AtomicOrdering {Monotonic,Release,Acquire,AcquireRelease,SequentiallyConsistent};
inline bool isReleaseOrStronger(AtomicOrdering o){return o==AtomicOrdering::Release||o==AtomicOrdering::AcquireRelease||o==AtomicOrdering::SequentiallyConsistent;}
inline bool isAcquireOrStronger(AtomicOrdering o){return o==AtomicOrdering::Acquire||o==AtomicOrdering::AcquireRelease||o==AtomicOrdering::SequentiallyConsistent;}
template<typename T>using function_ref=std::function<T>;
struct Type{bool fp;unsigned bits;bool isFloatTy()const{return fp && bits==32;}bool isIntegerTy(unsigned n)const{return !fp&&bits==n;}unsigned getScalarSizeInBits()const{return bits;}};
struct Value{nir_variable_mode memory=nir_var_mem_global;int n=0;Type ty{true,32};const Type*getType()const{return &ty;}};
}
struct Translator{
    nir_builder b{};nir_deref_instr token{};
    nir_variable_mode mode(const llvm::Value*p){return p->memory;}
    nir_deref_instr*deref(const llvm::Value*,llvm::Type*){return &token;}
    Value ordered(llvm::AtomicOrdering,nir_variable_mode,llvm::function_ref<Value()>);
    nir_deref_instr*atomicCell(const llvm::Value*,llvm::Type*);
};
#include "atomic.inc"
namespace shader{enum class Stage {Fragment,Compute};}
enum Kind {nir_tex_src_min_lod,nir_tex_src_bias,nir_tex_src_lod};
enum Op {nir_texop_tex,nir_texop_txb,nir_texop_txl};
struct Src{Kind src_type;int value;bool operator==(const Src&)const=default;};
using nir_def=llvm::Value;
inline nir_def*nir_u2u32(nir_builder*,nir_def*x){return x;}
inline nir_def*nir_i2i32(nir_builder*,nir_def*x){return x;}
inline nir_def*nir_f2f32(nir_builder*,nir_def*x){return x;}
inline nir_def*nir_imm_float(nir_builder*,int n){static nir_def v;v.n=n;return &v;}
inline bool isZero(const llvm::Value*v){return v->n==0;}
struct E {shader::Stage stage;};
struct Target{E entry;Op op=nir_texop_tex;std::vector<Src>sources;nir_def*heapSlot(const llvm::Value*p){return const_cast<nir_def*>(p);}};
struct Call{
    Target&t;nir_builder builder; std::vector<nir_def>args;
    unsigned count()const{return unsigned(args.size());}
    [[noreturn]]void refuse(const char*s)const{throw Refusal(s);}
    const llvm::Value *operand(unsigned i)const{if(i>=count())refuse("has too few operands");return &args.at(i);}
    nir_def*def(unsigned i)const{return const_cast<nir_def*>(operand(i));}
    uint64_t immediate(unsigned i)const{return operand(i)->n;}
    nir_builder*b()const{return const_cast<nir_builder*>(&builder);}
};
#include "texture.inc"
int main(){
    using O=llvm::AtomicOrdering;using S=shader::Stage;
    unsigned rules=0,access=0,tails=0,oldErrors=0,bad=0;
    const Event work={SCOPE_NONE,SCOPE_NONE,0,0};
    for(auto mode:{nir_var_mem_global,nir_var_mem_shared})for(auto order:{O::Monotonic,O::Release,O::Acquire,O::AcquireRelease,O::SequentiallyConsistent}){
        Translator tr;
        Value v=tr.ordered(order,mode,[&](){tr.b.log.push_back(work);return Value{41};});
        std::vector<Event>wanted;
        Scope s=mode==nir_var_mem_shared ? SCOPE_WORKGROUP:SCOPE_DEVICE;
        if(order==O::Release||order==O::AcquireRelease||order==O::SequentiallyConsistent)wanted.push_back({SCOPE_NONE,s,NIR_MEMORY_RELEASE,7});
        wanted.push_back(work);
        if(order==O::Acquire||order==O::AcquireRelease||order==O::SequentiallyConsistent)wanted.push_back({SCOPE_NONE,s,NIR_MEMORY_ACQUIRE,7});
        if(v.result!=41||tr.b.log!=wanted)++bad;
        ++rules;
    }
    for(auto mode:{nir_var_mem_global,nir_var_mem_shared,private_memory}) for(bool fp:{false,true}) for(unsigned bits:{8u,16u,32u,64u}){
        Translator tr;llvm::Value p{.memory=mode};llvm::Type ty{fp,bits};bool ok=false;
        try{ok=tr.atomicCell(&p,&ty)==&tr.token;}catch(const Refusal&){}
        if(ok!=(mode!=private_memory&&(bits==32||(bits==64&&!fp&&mode==nir_var_mem_global))))++bad;
        ++access;
    }
    for(auto stage:{S::Compute,S::Fragment})for(bool explicitLevel:{false,true})for(int lod:{-3,0,2})for(int rest:{0,1,2,3})for(int impl:{0,1}){
        Target tt{.entry={stage},.op=nir_texop_tex,.sources={}};Call c{tt,{},{}};
        c.args={{.n=explicitLevel}, {.n=lod}};
        if(rest)c.args.push_back({.n=rest==3?9:0,.ty={rest!=1,32}});
        bool refused=false;
        try{if(impl)candidate::tail(c);else baseline::tail(c);}catch(const Refusal&){refused=true;}
        ++tails;
        if(!rest&&!impl){if(refused)++oldErrors;else ++bad;continue;}
        std::vector<Src>want;
        const bool compute=stage==S::Compute;
        const auto wop=explicitLevel||compute?nir_texop_txl:lod!=0?nir_texop_txb:nir_texop_tex;
        if(explicitLevel)want.push_back({nir_tex_src_lod,lod});
        else if(lod)want.push_back({compute?nir_tex_src_lod:nir_tex_src_bias,lod});
        if(rest==3)want.push_back({nir_tex_src_min_lod,9});
        if(!explicitLevel&&compute&&!lod)want.push_back({nir_tex_src_lod,0});
        if(refused || tt.op!=wop || tt.sources!=want)++bad;
    }
    // Required operands must still be rejected; the fix only made the trailing minLOD optional.
    for(int len:{0,1})for(int impl:{0,1}){
        Target tt{.entry={S::Fragment},.op=nir_texop_tex,.sources={}};Call c{tt,{},{}};
        if(len)c.args.push_back({.n=1});
        bool refused=false;try{if(impl)candidate::tail(c);else baseline::tail(c);}catch(const Refusal&){refused=true;}
        if(!refused)++bad;
        ++tails;
    }
    std::cout<<"{\"atomic_order_cases\":"<<rules<<",\"atomic_cell_cases\":"<<access<<",\"lod_tail_cases\":"<<tails
             <<",\"baseline_missing_optional_failures\":"<<oldErrors<<",\"control_failures\":"<<bad<<"}\n";return bad!=0;
}
