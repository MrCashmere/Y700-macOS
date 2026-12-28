# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Run the same two-owner receipt test on the FC and pinned 1.0 routines.
The owner lookup and dequeue routines themselves are taken unchanged from
the sources. Input packet/IRQ/clock/firmware generation is not simulated.
"""
from pathlib import Path
import subprocess as sp


def part(text,start,end):
    if text.count(start)!=1: raise ValueError('unexpected media source: '+start)
    i=text.index(start); j=text.index(end,i+len(start))
    return text[i:j+len(end)]


def exercise(video,out,fixture,cxx):
    h=lambda n:(video/n).read_text()
    loader=h('VideoLoad.h'); board=h('Sm8750Video.cpp')
    dec=h('VideoSession.h');enc=h('VideoEncSession.h')
    s='// Original routines: keep the source tree/video LICENSE and per-file SPDX notices.\n#include <cstdint>\n'
    s+=part(loader,'constexpr unsigned kMaxSessions =',';')+'\n'+part(loader,'struct Sessions {','\n};')+'\n'
    s+='Sessions gSessions;\nnamespace stream { '+part(h('VideoStreamState.h'),'constexpr unsigned Credits =',',')[:-1]+'; }\n'
    s+='struct NativeOwner { '+part(dec,'struct OutputFrame {','};')+'\nOutputFrame outputs[stream::Credits]; unsigned outputCount=0,outputHead=0;\n'+part(dec,'bool popOutput(OutputFrame &f)', '\n  }')+'\n};\n'
    s+=part(enc,'struct EncOutput {','\n};')+'\nstruct NativeEncOwner { '+part(enc,'static constexpr unsigned kOutCap =',';')+' EncOutput outputs[kOutCap]; unsigned outHead=0,outCount=0;\n'+part(enc,'bool popOutput(EncOutput &out)','\n  }')+'\n};\n'
    s+='NativeOwner *gDecoders[kMaxSessions]{}; NativeEncOwner *gEncoders[kMaxSessions]{};\n'
    for f in ('NativeOwner *decoder(uint32_t sid)','NativeEncOwner *encoder(uint32_t sid)'):
        s+=part(board,f,'\n}')+'\n'
    unit=out.with_suffix('.cpp');unit.write_text(s+fixture.read_text())
    sp.run([cxx,'-std=c++17','-O1','-Wall','-Wextra','-Werror','-pthread','-fsanitize=address,undefined',
            '-fno-sanitize-recover=all',unit,'-o',out],check=True)
    sp.run([out],check=True)
