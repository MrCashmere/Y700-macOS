# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Identity of an actual unlinked candidate object, not merely the requested target triple."""
import struct

def version(v):return f'{v>>16}.{(v>>8)&255}.{v&255}'

def inspect_target(path):
    return inspect_macho(path,1)

def inspect_linked_bundle(path):
    return inspect_macho(path,8)

def inspect_macho(path,wanted_kind):
    data=path.read_bytes()
    if len(data)<32:raise ValueError('not a 64-bit Mach-O object: '+path.name)
    magic,cpu,sub,kind,ncmds,cmdbytes,_,_=struct.unpack_from('<8I',data)
    if (magic,cpu,sub & 0xffffff,kind)!=(0xfeedfacf,0x0100000c,2,wanted_kind):
        raise ValueError('wrong arm64e Mach-O kind: '+path.name)
    at=32;end=at+cmdbytes;build=None
    if end>len(data) or ncmds>cmdbytes//8:raise ValueError('invalid Mach-O command table')
    for _ in range(ncmds):
        if at+8>end:raise ValueError('short Mach-O command')
        cmd,size=struct.unpack_from('<2I',data,at)
        if size<8 or size%8 or at+size>end:raise ValueError('invalid Mach-O command length')
        if cmd==0x32: # LC_BUILD_VERSION
            if build is not None or size<24:raise ValueError('invalid or repeated LC_BUILD_VERSION')
            platform,minos,sdk,tools=struct.unpack_from('<4I',data,at+8)
            if size!=24+tools*8:raise ValueError('invalid LC_BUILD_VERSION size')
            build=(platform,minos,sdk)
        at+=size
    if at!=end or build is None:raise ValueError('missing or inconsistent Mach-O build metadata')
    platform,minos,sdk=build
    if platform!=1 or minos!=(26<<16):raise ValueError(f'wrong object platform/minos: {platform}/{version(minos)}')
    # Freestanding public leaves legitimately have sdk=0. SDK identity for the
    # full driver is checked against the separately supplied SDK; not inferred here.
    if wanted_kind==8 and sdk!=((26<<16)|(1<<8)):raise ValueError('wrong linked SDK version')
    return {'kind':'MH_OBJECT' if wanted_kind==1 else 'MH_BUNDLE','arch':'arm64e','platform':'macos','minos':version(minos),
            'sdk':version(sdk) if sdk else None}
