#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Offline only. Layer the panel input path onto the power-button baseline."""
import hashlib, json, struct, subprocess as sp, sys
from pathlib import Path
here=Path(__file__).resolve().parent
root=here.parent
sys.path.insert(0,str(root/'y700_power'))
import build_power as power
from build_power import av,display

touch_sha='5db8b81e9f40c1f8a5ae69e14431c03994f4f14dbaed0f3545f9ad6433f5ad2e'
digest=lambda b:hashlib.sha256(b).hexdigest()
def config_call(path):
    # Reuse one relocation from the inlined rotation implementation after
    # the checked OSNumber read. It will call the original out-of-line
    # requestRotation for existing requests. All caller checks precede this.
    data=bytearray(path.read_bytes())
    assert digest(data)==touch_sha
    cmds=dict(av.commands(data))
    sec=cmds[0x19]+72
    text=struct.unpack_from('<I',data,sec+48)[0]
    assert data[sec:sec+7]==b'__text\0'
    reloc,count=struct.unpack_from('<II',data,sec+56)
    entries=list(struct.iter_unpack('<II',data[reloc:reloc+8*count]))
    old=[v for v in entries if 0x3c34<=v[0]<0x3d8c]
    assert [x[0] for x in old]==[0x3cd4,0x3cd0]
    assert old[0][1]&0xffffff==old[1][1]&0xffffff
    def op(pc):return struct.unpack_from('<I',data,text+pc)[0]
    assert op(0x3c30)==0xd73f0931 and op(0x3c3c)==0xaa0003f5
    assert op(0x3d90)==0xa9437bfd and op(0x3b7c)==0x54001081
    assert op(0x3b94)==0x34000320 and op(0x3ba8)==0x34000280
    # Leave all shared blocks intact: in particular the pen configuration
    # worker wake path branches from 0x3ae0 to 0x3d10. Only the redundant
    # address computations lose their old relocation entries.
    assert op(0x3ae0)==0x54001181 and op(0x3d10)==0x39470268
    for pc in (0x3cd0,0x3cd4):
        struct.pack_into('<I',data,text+pc,0xd503201f)
    struct.pack_into('<IIII',data,text+0x3c34,0xaa0003e1,0xaa1303e0,0x94000000,av.branch(0x3c40,0x3d90))
    entries=[v for v in entries if v not in old]+[(0x3c3c,0x2d000000)]
    assert len(entries)==count-1
    struct.pack_into('<I',data,sec+60,len(entries))
    for i,v in enumerate(sorted(entries, key=lambda e:-e[0])):
        struct.pack_into('<II',data,reloc+8*i,*v)
    struct.pack_into('<Q',data,reloc+8*len(entries),0)
    path.write_bytes(data)
    return digest(data)

def overlay(extra_flags=()):
    power.overlay()
    directory=display.k/'ErhaiTouch'
    t=directory/'Nt36536.o'
    power.check_layout(t,{0x5830:'ldr x8, [x0, #0x1e8]',0x583c:'ldrb w8, [x0, #0x20f]',
        0x8e68:'mov w1, #0x73',0x553c:'mov w14, #0xc',0x55f8:'strb w17, [x1]',
        0x55fc:'strb wzr, [x1, #0x1]',0x5604:'stp w0, w3, [x1, #0x4]',
        0x55f0:'mov w0, w1',0x560c:'add x1, sp, #0xa0',0x5610:'mov x0, x19'})
    assert digest(t.read_bytes())==touch_sha
    base=t.read_bytes()
    section=dict(av.commands(base))[0x19]+72
    start=struct.unpack_from('<I',base,section+48)[0]
    obj=directory/'Y700Native.o'
    av.cc(here/'driver.cpp',obj,['-mgeneral-regs-only','-fno-builtin',*extra_flags])
    calls={0x5614:'y7_contacts',0x3c3c:'y7_configure',0x8e74:'y7_descriptor',
           0x28bc:'y7_cancel',0x54ac:'y7_cancel',0x6288:'y7_cancel',0x6dac:'y7_cancel'}
    # Preserve the SPI endpoint in x3, then set up the original frame pointer
    # immediately before the descriptor call. The original x3 was false.
    av.patch(t,config_call(t),{0x8e58:(0x910043fd,0xaa0003e3),
                               0x8e70:(0x52800003,0x910043fd)},calls)
    data=t.read_bytes()
    changed={pc for pc in range(0,0xacc0,4)
        if data[start+pc:start+pc+4]!=base[start+pc:start+pc+4]}
    assert changed=={0x3c34,0x3c38,0x3c3c,0x3c40,0x3cd0,0x3cd4,0x8e58,0x8e70}, changed
    assert base[start+0x3d10:start+0x3d38]==data[start+0x3d10:start+0x3d38]
    asm=sp.check_output(['llvm-objdump','-r',t],text=True)
    for pc,symbol in calls.items():
        assert any(l.split()==[f'{pc:016x}','ARM64_RELOC_BRANCH26','_'+symbol] for l in asm.splitlines()),symbol
    objects=directory/'objects.json'
    objs=json.loads(objects.read_text())
    assert not any('Y700Native' in x for x in objs)
    objects.write_text(json.dumps(objs+['/build/native-kexts/ErhaiTouch/Y700Native.o']))
    print('PASS touch event, cancellation, descriptor and authorized geometry registration')
