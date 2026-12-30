// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Portable ABI record sizes and offsets only. No GPU or commands submitted.
#include "shader_abi.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace shader;
static unsigned checks=0,failures=0;
#define CHECK(p) do {++checks;if(!(p)){++failures;if(failures<=8)std::fprintf(stderr,"behavior mismatch %d\n",__LINE__);}}while(0)
static uint32_t next(uint32_t &n){n^=n<<13;n^=n>>17;n^=n<<5;return n;}
static void r81(){ // Buffer addresses and strides are indexed by sparse masks, not by highest populated slot.
    uint32_t rng=17;
    for(unsigned sample=0;sample<1024;++sample){
        Arguments a{};a.buffers=next(rng)&0x7fffffffu;a.strides=next(rng)&a.buffers;
        std::vector<unsigned> bound,withStride;
        for(unsigned i=0;i<31;++i){if(a.buffers&(1u<<i))bound.push_back(i);if(a.strides&(1u<<i))withStride.push_back(i);}
        uint32_t off=0;for(unsigned i:bound){CHECK(a.bufferOffset(i)==off);off+=8;}
        for(unsigned i:withStride){CHECK(a.strideOffset(i)==off);off+=4;}
        CHECK(a.bytes()==off);
    }
}
static void r82(){ // Texture index 63->64 bank transition uses count of first bank, not a 32-bit/truncated mask.
    uint32_t rng=912;
    for(unsigned sample=0;sample<512;++sample){
        Arguments a{};a.buffers=sample&0x7ffu;
        a.textures[0]=(uint64_t(next(rng))<<32)|next(rng);
        a.textures[1]=(uint64_t(next(rng))<<32)|next(rng);
        uint32_t off=0;for(unsigned i=0;i<31;++i)if(a.buffers&(1u<<i))off+=8;
        for(unsigned i=0;i<128;++i){CHECK(a.textureOffset(i)==off);if(a.textures[i/64]&(uint64_t(1)<<(i%64)))off+=4;}
        CHECK(a.textureOffset(128)==off&&a.bytes()==off);
    }
}
static void r83(){ // Sampler (including constant-sampler upper half), shared memory, strides and coded textures never overlap.
    uint32_t rng=37;
    for(unsigned sample=0;sample<400;++sample){
        Arguments a{};a.buffers=1u<<((sample+13)%31);a.strides=a.buffers;
        a.textures[0]=1ull<<(sample%64);a.textures[1]=1ull<<((sample+3)%64);
        a.samplers=next(rng);a.threadgroupBuffers=next(rng);a.codedTextures=a.textures[0];
        uint32_t o=16;
        for(unsigned i=0;i<32;++i){CHECK(a.samplerOffset(i)==o);if(a.samplers&(1u<<i))o+=4;}
        for(unsigned i=0;i<32;++i){CHECK(a.threadgroupOffset(i)==o);if(a.threadgroupBuffers&(1u<<i))o+=4;}
        CHECK(a.strideOffset((sample+13)%31)==o);o+=4;
        CHECK(a.codesOffset(sample%64)==o);o+=sizeof(TextureCodes);
        CHECK(a.gridOffset()==o&&a.bytes()==o);
    }
}
static void r84(){ // ofCommands shifts buffers/strides into a 16-byte table; command grid owns shared memory.
    uint32_t rng=621;
    for(unsigned sample=0;sample<800;++sample){
        Arguments a{};a.buffers=next(rng)&0x7fffffffu;a.strides=next(rng)&a.buffers;
        a.threadgroupBuffers=next(rng);a.readsGrid=1;a.samplers=0x8001;a.textures[1]=9;
        auto b=a.ofCommands();CHECK(b.buffers==a.buffers&&b.strides==a.strides&&b.textures[1]==9&&b.samplers==0x8001);
        CHECK(b.buffersApart==1&&b.threadgroupBuffers==0&&b.readsGrid==0);
        for(unsigned i=0;i<31;++i){CHECK(b.bufferOffset(i)==i*16u);CHECK(b.strideOffset(i)==i*16u+8);}
        CHECK(b.textureOffset(64)==0&&b.textureOffset(67)==4&&b.bytes()==16);
        CHECK(a.buffersApart==0&&a.readsGrid==1&&a.threadgroupBuffers!=0);
    }
}
static void r85(){ // Variant trailing records: aligned draw/PassArguments vs ordinary Grid without trailing padding.
    for(unsigned textureCount=0;textureCount<20;++textureCount)for(unsigned samplers=0;samplers<12;++samplers)for(unsigned form=0;form<5;++form){
        Arguments a{};a.textures[0]=(1ull<<textureCount)-1;a.samplers=(1u<<samplers)-1;
        if(form==1)a.readsGrid=1;
        if(form==2)a.readsPositions=1;
        if(form==3)a.readsTiles=1;
        if(form==4)a.tessellated=1;
        unsigned base=(textureCount+samplers)*4, aligned=base+(base%8?4:0);
        unsigned trailing=form==2||form==3?24:form==4?32:0;
        CHECK(sizeof(Grid)==36&&sizeof(PassArguments)==24&&sizeof(TessellationFactors)==32);
        CHECK(a.gridOffset()==base&&a.drawOffset()==aligned);
        CHECK(a.drawBytes()==trailing&&a.bytes()==(trailing?aligned+trailing:base+(form==1?36:0)));
    }
}
static void r86(){ // Packed two-view layer/viewport selectors preserve both halves and the valid marker.
    for(unsigned layer=0;layer<2048;++layer)for(unsigned viewport=0;viewport<16;++viewport){
        uint32_t pair=viewPlace(0,layer,viewport)|viewPlace(1,2047-layer,15-viewport);
        uint32_t lo=pair&65535u,hi=pair>>16;
        CHECK((lo>>15)==1 && (hi>>15)==1);
        CHECK(lo%2048==layer&&hi%2048==2047-layer);
        CHECK((lo/2048)%16==viewport&&(hi/2048)%16==15-viewport);
    }
}
static void r87(){ // Compiler function handles must preserve agreed byte-wise names including UTF-8 and reserved-low IDs.
    // Golden values independently calculated in the runner using byte FNV-1a and postmix.
    extern const std::array<uint64_t,16> handles;
    const std::array<std::string_view,16> names={"","a","A","main","kernel","vertex","fragment","map","vector_add","outer.inner","métal","着色器","a0","a1","foo_bar","foo.bar"};
    for(unsigned i=0;i<names.size();++i){
        auto h=functionHandle(names[i]);CHECK(h==handles[i]);CHECK(uint32_t(h)>2);CHECK(h==functionHandle(names[i]));
    }
}
static void r88(){ // Texture resource ID stores a sample descriptor and spaced writable levels for ordinary view pools.
    for(uint32_t slot:{0u,1u,7u,31u,1024u,65536u})for(uint32_t apart:{1u,2u,3u,8u,64u,512u})for(unsigned levels=1;levels<=12;++levels){
        uint64_t id=textureID(slot,apart);
        CHECK(uint32_t(id)==slot&&uint32_t(id>>32)==apart);
        std::vector<uint32_t> expected;uint32_t p=slot;
        for(unsigned l=0;l<levels;++l){p+=apart;expected.push_back(p);}
        for(unsigned l=0;l<levels;++l){CHECK(writableSlot(uint32_t(id),l,uint32_t(id>>32))==expected[l]);CHECK(expected[l]>slot);}
    }
}
static void r89(){ // Draw command descriptor boundary arithmetic for ordinary/patch and inherited pipeline/buffers.
    for(unsigned v:{0u,1u,8u,31u})for(unsigned f:{0u,1u,9u,31u})for(unsigned flags=0;flags<16;++flags){
        bool ip=flags&1,ib=flags&2,strides=flags&4,patch=flags&8;
        auto c=DrawCommand::layout(19,ip,ib,v,f,strides,patch);
        unsigned work=0,fragment=0;
        if(!ib){fragment=24+16*v;work=fragment+16*f;}
        unsigned strideAt=work+(ip?0:32),drawAt=strideAt+(strides&&!ib?8*v:0);
        unsigned drawBytes=patch?264:80,bytes=drawAt+drawBytes+8;
        CHECK(c.count==19&&c.patches==unsigned(patch)&&c.work==work);
        CHECK(c.copied==(ib?0u:20u)&&c.vertexBuffers==(ib?0u:v)&&c.fragmentBuffers==(ib?0u:f)&&c.fragmentTable==fragment);
        CHECK(c.strides==strideAt&&c.draw==drawAt&&c.workWords==(drawAt+drawBytes-work)/4);
        CHECK(c.stride==bytes&&c.grid==0&&c.kernelTable==0);
    }
}
static void r90(){ // Dispatch command descriptor rounds shared-memory words and inline table separately.
    for(unsigned t=0;t<=31;++t)for(unsigned k:{0u,1u,9u,31u})for(bool inherited:{false,true}){
        auto c=DispatchCommand::layout(19,inherited,k,t);
        const unsigned beforeTable=16*((sizeof(DispatchCommand)+(t+1)*4+15)/16);
        CHECK(c.grid==120u&&c.work==20u&&c.copied==20u);
        CHECK(c.threadgroupBuffers==t&&c.count==19&&c.kernelBuffers==(inherited?0u:k));
        CHECK(c.kernelTable==(inherited?0u:beforeTable)&&c.stride==beforeTable+(inherited?0u:16*k));
        CHECK(c.workWords==(beforeTable-20)/4&&c.stride%16==0&&c.vertexBuffers==0);
    }
}
#include "handles.inc"
int main(int argc,char**argv){
    if(argc!=2)return 3;
    int r=std::atoi(argv[1]);
    void(*f[])()={r81,r82,r83,r84,r85,r86,r87,r88,r89,r90};if(r<81||r>90)return 3;
    f[r-81]();std::printf("{\"checks\":%u,\"mismatches\":%u}\n",checks,failures);return failures?2:0;
}
