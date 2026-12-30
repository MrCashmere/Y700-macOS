// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Execute exact extracted scalar lowering bodies over a single-lane host model of the NIR primitives they emit.
// Does not model driver flush-to-zero, compiler optimizations or IR3. The oracle never calls a lowering body.
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
using U=uint32_t;
using H=_Float16;
static_assert(sizeof(H)==2 && std::numeric_limits<float>::is_iec559);
struct nir_def { U u; int bit_size; };
struct nir_builder {
    std::array<nir_def,192> values{}; size_t used=0;
    nir_def *make(U u, int n=32) {
        if(used==values.size()) std::abort();
        values[used]={n==16 ? u & 65535u : u,n}; return &values[used++];
    }
};
struct Exact { explicit Exact(nir_builder *) {} };
static float asfloat(U u){return std::bit_cast<float>(u);}
static U raw(float x,int bits) {return bits==16 ? std::bit_cast<uint16_t>(H(x)) : std::bit_cast<U>(x);}
static float fp(nir_def *x){return x->bit_size==16?float(std::bit_cast<H>(uint16_t(x->u))):asfloat(x->u);}
inline nir_def *like(nir_builder *b,nir_def *x,double y){return b->make(raw(float(y),x->bit_size),x->bit_size);}
#define FP2(name,expr) inline nir_def *nir_##name(nir_builder*b,nir_def*x,nir_def*y){return like(b,x,expr);}
FP2(fsub,fp(x)-fp(y)) FP2(fadd,fp(x)+fp(y)) FP2(fmul,fp(x)*fp(y)) FP2(fdiv,fp(x)/fp(y))
FP2(copysign,std::copysign(fp(x),fp(y)))
inline nir_def *nir_fmul_imm(nir_builder*b,nir_def*x,float k){return like(b,x,fp(x)*k);}
inline nir_def *nir_ftrunc(nir_builder*b,nir_def*x){return like(b,x,std::trunc(fp(x)));}
inline nir_def *nir_fabs(nir_builder*b,nir_def*x){return like(b,x,std::fabs(fp(x)));}
inline nir_def *nir_f2f32(nir_builder*b,nir_def*x){return b->make(raw(fp(x),32));}
inline nir_def *nir_f2f16_rtne(nir_builder*b,nir_def*x){return b->make(raw(fp(x),16),16);}
inline nir_def *nir_bcsel(nir_builder*,nir_def*c,nir_def*x,nir_def*y){return c->u ? x : y;}
#define CMP(name,expr) inline nir_def *nir_##name(nir_builder*b,nir_def*x,nir_def*y){return b->make(expr);}
CMP(flt,fp(x)<fp(y)) CMP(fge,fp(x)>=fp(y)) CMP(fneu,fp(x)!=fp(y)) CMP(ult,x->u<y->u)
#define IMMCMP(name,T,expr) inline nir_def *nir_##name(nir_builder*b,nir_def*x,T y){return b->make(expr);}
IMMCMP(fge_imm,float,fp(x)>=y) IMMCMP(flt_imm,float,fp(x)<y) IMMCMP(ieq_imm,U,x->u==y) IMMCMP(uge_imm,U,x->u>=y)
inline nir_def *nir_imm_int(nir_builder*b,U v){return b->make(v);}
inline nir_def *nir_imm_intN_t(nir_builder*b,U v,int bits){return b->make(v,bits);}
inline nir_def *nir_u2u32(nir_builder*b,nir_def*x){return b->make(x->u);}
inline nir_def *nir_u2u16(nir_builder*b,nir_def*x){return b->make(x->u,16);}
#define INT2(name,expr) inline nir_def *nir_##name(nir_builder*b,nir_def*x,nir_def*y){return b->make(expr,x->bit_size);}
INT2(iadd,x->u+y->u) INT2(isub,x->u-y->u) INT2(imul,x->u*y->u) INT2(ishl,x->u<<(y->u&31))
INT2(ior,x->u|y->u) INT2(umod,x->u%y->u) INT2(umin,std::min(x->u,y->u))
#define INTIMM(name,expr) inline nir_def *nir_##name(nir_builder*b,nir_def*x,U y){return b->make(expr,x->bit_size);}
INTIMM(iadd_imm,x->u+y) INTIMM(ushr_imm,x->u>>(y&31)) INTIMM(ishl_imm,x->u<<(y&31))
INTIMM(iand_imm,x->u&y) INTIMM(umax_imm,std::max(x->u,y)) INTIMM(imax_imm,U(std::max(std::bit_cast<int32_t>(x->u),std::bit_cast<int32_t>(y))))
inline nir_def *nir_isub_imm(nir_builder*b,U y,nir_def*x){return b->make(y-x->u,x->bit_size);}
inline nir_def *nir_ufind_msb(nir_builder*b,nir_def*x){return b->make(x->u ? U(31-std::countl_zero(x->u)) : ~U(0));}
#include "scalar.inc"
static U bf_ref(U u) {
    if(std::isnan(asfloat(u))) return 0x7fc0;
    const U high=u>>16,lo=u&65535u;
    return (high+(lo>0x8000 || (lo==0x8000 && (high&1)))) & 65535u;
}
int main(){
    nir_builder b;
    uint64_t folds=0, bfcasts=0, bfrem=0, halves=0, old_fail=0,bad=0;
    auto check=[&](U got,U wanted){if(got!=wanted){if(bad++<4)std::cerr<<"mismatch got="<<got<<" wanted="<<wanted<<"\n";}};
    auto run_round=[&](U u,int n){
        b.used=0; auto*x=b.make(u,n); float v=fp(x);
        if(std::isnan(v)) return;
        const U ref=raw(std::round(v),n); ++folds;
        if(baseline::roundAway(&b,x)->u!=ref) ++old_fail;
        check(candidate::roundAway(&b,x)->u,ref);
    };
    auto run_fp=[&](U u){b.used=0;auto*x=b.make(u);check(candidate::floatToBfloat(&b,x)->u,bf_ref(u));++bfcasts;};
    U rng=0x1e37ac93;
    auto next=[&](){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;};
    for(U i=0;i<65536;i++){
        run_round(i,16); run_round(next(),32);
        b.used=0; auto*x=b.make(i,16); check(candidate::bfloatToFloat(&b,x)->u,i<<16); ++bfcasts;
        for(U tail:{0u,0x7fffu,0x8000u,0x8001u,0xffffu})run_fp((i<<16)|tail);
        // Exercise all numerators, 10 distinct denominator selections per format including extremes.
        for(U d:{0u,1u,0x80u,0x3f80u,0x437fu,0x7f7fu,0x7f80u,0x7fc1u,next()&65535u,next()&65535u}){
            b.used=0;auto*l=b.make(i,16),*r=b.make(d,16);
            U got=candidate::bfloatRemainder(&b,l,r)->u;
            const double rem=std::fmod(double(asfloat(i<<16)),double(asfloat(d<<16)));
            check(got,std::isnan(rem)?0x7fc0u:bf_ref(raw(float(rem),32))); ++bfrem;
            b.used=0;l=b.make(i,16);r=b.make(d,16);
            auto*v=candidate::halfRemainder(&b,l,r);
            const float expected=std::fmod(fp(l),fp(r));
            if(std::isnan(expected)){check(std::isnan(fp(v)),true);}else{check(v->u,raw(expected,16));}
            ++halves;
        }
    }
    for(U v:{0u,0x80000000u,0xbf000000u,0xbeffffffu,0x7f800000u,0xff800000u})run_round(v,32);
    // Both bit-adjacent neighbors of representable binary32 half-integers, beyond sparse random sampling.
    uint64_t midStart=folds,oldMid=old_fail,badMid=bad;
    auto midpoint=[&](unsigned k){
        U at=raw(float(k)+0.5f,32);
        for(U mag:{at-1,at,at+1})for(U sign:{0u,0x80000000u})run_round(mag|sign,32);
    };
    for(unsigned k=0;k<1024;++k)midpoint(k);
    for(unsigned e=10;e<=22;++e){unsigned edge=1u<<e;for(unsigned k:{edge-1,edge,edge+1})midpoint(k);}
    std::cout<<"{\"midpoint_cases\":"<<folds-midStart<<",\"midpoint_old_mismatches\":"<<old_fail-oldMid
             <<",\"midpoint_candidate_mismatches\":"<<bad-badMid<<","
             <<"\"round_cases\":"<<folds<<",\"bfloat_cast_cases\":"<<bfcasts<<",\"bfloat_remainder_cases\":"<<bfrem
             <<",\"half_remainder_cases\":"<<halves<<",\"baseline_round_failures\":"<<old_fail<<",\"candidate_failures\":"<<bad<<"}\n";
    return bad || !old_fail;
}
