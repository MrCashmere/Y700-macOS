# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Offline C++ replay of the staged Metal4 setters' admission prefixes. No Apple SDK/GPU."""
import re
import subprocess
from pathlib import Path

def replay(t, out, cxx):
    out=out.resolve()
    src=(t/'driver/metal4/ArgumentTable.mm').read_text()
    args=(t/'driver/Arguments.h').read_text()
    def match(rx, s):
        found=re.findall(rx,s,re.S)
        if len(found)!=1: raise ValueError('unexpected staged source: '+rx)
        return found[0]
    # Do not assume fixed limits independently of the source arrays they protect.
    caps=[]
    for array, name in [('_buffers','bufferCapacity'),('_textures','textureCapacity'),('_samplers','samplerCapacity')]:
        x=match(re.escape(array)+r'\[(\w+)\] = \{\};',args)
        caps.append(int(x) if x.isdigit() else int(match(r'\b'+re.escape(x)+r'\s*=\s*(\d+)',args)))
    # These are the production statements up to the first binding side effect.
    # On the pre-fix tree all three prefixes are empty. Report a failure in
    # regular in-backing-range slots, never perform an actual out-of-bounds access.
    guards=[]
    for signature, first_effect in [
        ('attributeStride:(NSUInteger)stride atIndex:(NSUInteger)index','_arguments.setAddress('),
        ('setTexture:(MTLResourceID)texture atIndex:(NSUInteger)index','AdrenoTexture *special ='),
        ('setSamplerState:(MTLResourceID)sampler atIndex:(NSUInteger)index','_arguments.setSampler(')]:
        guard=match(re.escape(signature)+r'\s*\{(.*?)'+re.escape(first_effect),src)
        guards.append(guard.replace('@"','"'))
    wrapped='\n'.join('void '+role+'(size_t index) {'+guard+' ++writes; }'
                       for role,guard in zip(('b','t','s'),guards))
    init=match(r'initWithDevice:\(AdrenoDevice \*\)device descriptor:\(MTL4ArgumentTableDescriptor \*\)descriptor \{(.*?)if \(!\(self = \[super',src)
    init=init.replace('return nil;', 'return false;').replace('descriptor.max','descriptor->max')
    if 'if (!descriptor || !limits.fits(' in src:
        if 'descriptor.maxSamplerStateBindCount' not in src: raise ValueError('sampler capacity source absent')
        if not all(('_limits.'+kind+'(') in src for kind in ('buffer','texture','sampler')): raise ValueError('incomplete')
        if '_limits.buffer(i) ? _arguments.buffer(unsigned(i)).address() : 0' not in src: raise ValueError('readback bound drift')
    for path in ['[self setAddress:address attributeStride:0 atIndex:index];',
                 '[self setAddress:resource._impl atIndex:index];']:
        if src.count(path)!=1: raise ValueError('binding overload no longer delegates')
    host=out/'metal4-binding-replay.cpp'; exe=out/'metal4-binding-replay'
    host.write_text('''// Host-only replay: real staged admission prefixes, fixture side-effect counter.
#include "MetalRange.h"
#include <cstdio>
#include <limits>
using namespace y700::metal4;
struct StageArguments {enum : size_t {bufferCapacity=%d,textureCapacity=%d,samplerCapacity=%d};};
struct Descriptor {size_t maxBufferBindCount, maxTextureBindCount, maxSamplerStateBindCount;};
bool accept(const Descriptor* descriptor) {''' % tuple(caps)+init+'''return true;}
struct Probe {
  Bindings _limits; unsigned writes=0, refusals=0;
  void logRefusal(const char*) {++refusals;}
'''+wrapped+'''\n};
int main() {
  constexpr size_t b=%d,t=%d,s=%d;
  static_assert(Bindings{b,t,s}.fits(b,t,s));
  static_assert(!Bindings{b+1,t,s}.fits(b,t,s) && !Bindings{b,t+1,s}.fits(b,t,s) && !Bindings{b,t,s+1}.fits(b,t,s));
  static_assert(!Bindings{0,0,std::numeric_limits<size_t>::max()}.fits(b,t,s));
  unsigned checks=0, failures=0;
  for (const auto d: {Descriptor{0,0,0}, Descriptor{b,t,s}, Descriptor{b+1,t,s},
                       Descriptor{b,t+1,s},Descriptor{b,t,s+1}}) {
    ++checks;
    if (accept(&d)!=(d.maxBufferBindCount<=b && d.maxTextureBindCount<=t && d.maxSamplerStateBindCount<=s)) ++failures;
  }
  for (size_t cap: {size_t(0), size_t(1), size_t(3)}) for (size_t i=0;i<5;i++) {
    Probe p{{cap,cap,cap}};
    p.b(i); p.t(i); p.s(i);
    if(p.writes!=(i<cap ? 3u:0u) || p.refusals!=(i<cap ? 0u:3u)) ++failures;
    checks+=3;
  }
  // Distinct descriptor limits; the texture setter may not use the buffer count.
  Probe q{{1,3,0}}; q.b(1);q.t(1);q.s(0);
  if(q.writes!=1 || q.refusals!=2) ++failures;
  std::printf("Metal4 staged bind guards: %%u checks, %%u failing rows; backing %%zu/%%zu/%%zu\\n",
               checks+3,failures,b,t,s);
  return failures ? 1 : 0;
}''' % tuple(caps))
    subprocess.run([cxx,'-std=c++20','-O2','-Wall','-Wextra','-Werror','-Wno-unused-parameter',
                    '-include','initializer_list','-I',t/'driver/metal4',host,'-o',exe],check=True)
    subprocess.run([exe],check=True)
