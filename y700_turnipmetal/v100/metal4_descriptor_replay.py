# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Replay actual descriptor heap copy and view-pool writer against private RAM.
No Metal driver, GPU, Vulkan libraries or native objects. Identical addresses
are detected before memcpy rather than performing an undefined host copy.
"""
import re
import subprocess

def unique(pattern,text):
    found=re.findall(pattern,text,re.S|re.M)
    if len(found)!=1:raise ValueError('unexpected fixed descriptor source: '+pattern)
    return found[0]

def exercise(t,out,cxx):
    out=out.resolve()
    shader=(t/'shader_abi.h').read_text()
    # Extract actual slot math and actual buffer copy, not an independent
    # implementation that happens to agree with the same incorrect oracle.
    helpers=[]
    for name in ('heapSlotBytes','writableSlot','textureID'):
        rows=[x for x in shader.splitlines() if x.startswith('constexpr ') and name in x.split('=')[0]]
        if len(rows)!=1:raise ValueError('changed shader descriptor ABI '+name)
        helpers.append(rows[0])
    heap=(t/'backend/heap.cc').read_text()
    raw=unique(r'(void copyTexture\(Device \*d, TextureSlots from, TextureSlots to, uint32_t writableLevels\) \{.*?^\})',heap)
    pool=(t/'driver/metal4/TextureViewPool.mm').read_text()
    writer=unique(r'- \(MTLResourceID\)placeLocked:.*?__attribute__\(\(objc_direct\)\) (\{.*?^\})',pool)
    writer=writer.replace('self.apart','apart()').replace('_owner->_gpu','gpu').replace('@"','"')
    callback='[self placeLocked:{source->_first + uint32_t(from), source.apart}\n                    levels:source->_views[from].levels at:to];'
    if pool.count(callback)!=1 or 'y700::metal4::copyViews(source->_views.size(), _views.size(), range.location, index,' not in pool:
        raise ValueError('actual FC descriptor copy call changed')
    body=(out/'fc-descriptor-replay.cpp')
    body.write_text('''// Host-only; two exact production function bodies from their BSD sources.
#include "MetalRange.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>
namespace shader {
'''+ '\n'.join(helpers)+'''
}
namespace adreno {
struct TextureSlots {uint32_t first,apart;};
struct Heap {
  std::mutex mutex;
  std::array<std::array<unsigned char,shader::heapSlotBytes>,512> slots{};
};
struct Device {Heap heap;};
Device &state(Device *d){return *d;}
unsigned char *descriptor(Heap &h,uint32_t at){return h.slots.at(at).data();}
unsigned aliases=0,copies=0;
void checkedCopy(void *to,const void *from,size_t bytes){
  ++copies;
  if(to==from){++aliases;return;} // do not execute aliased memcpy
  std::memcpy(to,from,bytes);
}
#define memcpy checkedCopy
'''+raw+'''
#undef memcpy
}
struct MTLResourceID {uint64_t id;};
struct View {uint8_t levels;uint32_t own;};
void logRefusal(const char*) {}
struct Pool {
  adreno::Device *gpu;uint32_t _first;std::vector<View> _views;
  uint32_t apart(){return std::max<uint32_t>(2,uint32_t(_views.size()));}
  MTLResourceID placeLocked(adreno::TextureSlots slots,uint8_t levels,size_t index)
'''+writer+'''
  bool transfer(Pool *source,size_t first,size_t index,size_t count){
    return y700::metal4::copyViews(source->_views.size(),_views.size(),first,index,count,source==this,[&](size_t from,size_t to){
      placeLocked({source->_first+uint32_t(from),source->apart()},source->_views[from].levels,to);
    });
  }
};
using Image=std::array<unsigned char,4>;
Image read(Pool &p,unsigned index){
  Image v{};
  auto &slots=p.gpu->heap.slots;
  v[0]=slots[p._first+index][0];
  for(unsigned l=0;l<3;++l)v[l+1]=slots[shader::writableSlot(p._first+index,l,p.apart())][0];
  return v;
}
bool mirrors(Pool &p){
  for(unsigned i=0;i<p._views.size();++i) {
    auto v=read(p,i);auto &slots=p.gpu->heap.slots;
    for(unsigned l=0;l<4;++l)if(slots[p._views[i].own+l][0]!=v[l])return false;
  }
  return true;
}
void seed(Pool &p,unsigned n,unsigned tag,unsigned variant,unsigned own){
  for(unsigned i=0;i<n;++i){
    const unsigned levels=(tag+i+variant)%4;
    p._views.push_back({uint8_t(levels),own+i*8});
  }
  auto &slots=p.gpu->heap.slots;
  for(unsigned i=0;i<n;++i)for(unsigned k=0;k<=p._views[i].levels;++k){
    const uint8_t v=uint8_t(1+tag*16+i*4+k);
    const unsigned at=k?shader::writableSlot(p._first+i,k-1,p.apart()):p._first+i;
    slots[at].fill(v);slots[p._views[i].own+k].fill(v);
  }
}
int main(){
  unsigned count=0,fail=0,identity=0,alias=0;
  for(unsigned n=1;n<=4;++n)for(unsigned m=1;m<=4;++m)
  for(unsigned variant=0;variant<4;++variant)for(bool same:{false,true}){
    if(same&&n!=m)continue;
    for(unsigned i=0;i<=n;++i)for(unsigned j=0;j<=m;++j)for(unsigned len=0;len<=std::min(n-i,m-j);++len){
      adreno::Device dev;
      Pool src{&dev,16,{}},dst{&dev,100,{}};
      seed(src,n,1,variant,300);seed(dst,m,2,variant,380);
      Pool &to=same?src:dst;
      std::vector<Image> original,expected;std::vector<uint8_t> levels;
      for(unsigned k=0;k<n;++k)original.push_back(read(src,k));
      for(unsigned k=0;k<m;++k){expected.push_back(read(to,k));levels.push_back(to._views[k].levels);}
      for(unsigned k=0;k<len;++k){expected[j+k]=original[i+k];levels[j+k]=src._views[i+k].levels;}
      adreno::aliases=adreno::copies=0;
      bool ok=to.transfer(&src,i,j,len);
      bool matches=ok&&mirrors(to);
      for(unsigned k=0;k<m;++k)matches=matches&&read(to,k)==expected[k]&&to._views[k].levels==levels[k];
      if(same&&i==j&&len){++identity;matches=matches&&!adreno::copies;}
      alias+=adreno::aliases;
      if(!matches||adreno::aliases)++fail;
      ++count;
    }
  }
  std::printf("Metal4 production descriptor replay: %u valid transfers; %u self-identities; %u aliased memcpy attempts; %u failing rows\\n",count,identity,alias,fail);
  return fail?1:0;
}
''')
    exe=out/'fc-descriptor-replay'
    subprocess.run([cxx,'-std=c++20','-O2','-Wall','-Wextra','-Werror','-I',t/'driver/metal4',body,'-o',exe],check=True)
    subprocess.run([exe],check=True)
