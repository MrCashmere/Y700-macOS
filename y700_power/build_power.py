#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build TB322FU short press support on the v0.14.0 Y700 input baseline."""
import json
from pathlib import Path
import subprocess as sp
import sys

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parent/'y700_input'))
import build_input
from build_input import display, av
policy = av.REPO/'drivers/common/policy/Sm8750Policy'

def add(module, name):
    d = display.k/module
    obj = d/('Y700'+name.title()+'.o')
    av.cc(here/(name+'.cpp'), obj, ['-I',policy])
    lst = d/'objects.json'
    path = '/build/native-kexts/'+module+'/'+obj.name
    files = json.loads(lst.read_text())
    assert path not in files
    lst.write_text(json.dumps(files+[path]))

def check_layout(obj, checks):
    asm = sp.check_output(['llvm-objdump','-d','--no-show-raw-insn',obj], text=True)
    ops = {int(t.split(':')[0],16): ' '.join(t.split(':')[1].split(';')[0].split())
           for t in asm.splitlines() if ':' in t and t.split(':')[0].strip().isalnum()
           and all(c in '0123456789abcdef' for c in t.split(':')[0].strip())}
    for pc, expected in checks.items():
        assert ops[pc] == expected, (hex(pc), ops[pc], expected)

def overlay():
    build_input.buttons()
    b = display.k/'ErhaiButtons/ErhaiButtons.o'
    s = display.k/'Sm8750Policy/Sm8750Policy.o'
    test = display.work/'power_test'
    av.run('clang++','-std=c++17','-Wall','-Wextra','-Werror','-O2','-I',policy,here/'test.cpp','-o',test)
    av.run(test)
    check_layout(s, {0x4090:'add x29, sp, #0x140', 0x4104:'sub x8, x29, #0x54',
        0x4134:'ldrb w8, [x19, #0xa0]',0x4140:'ldrb w8, [x19, #0xac]',
        0x4310:'add x1, sp, #0x20',0x4340:'ldurb w8, [x29, #-0x4d]',
        0x434c:'ldurb w8, [x29, #-0x51]'})
    check_layout(b, {0x3120:'mov x20, x2', 0x31ac:'mov x0, x19',
                     0x31b8:'mov x1, x20',0x32e0:'strb w9, [x19, #0xb1]'})
    # Keep the same two existing drivers, the old short/long threshold, and
    # the original policy's display observation and power-on action.
    add('Sm8750Policy','policy')
    add('ErhaiButtons','buttons')
    av.patch(s, 'cda9da9a51801ea5a9ec58fa02ea23955a69dfdfe6afdbc8aba0018f470b20d6', {
        0x4230:(0x52800015,0x52800000), # keyboard-wake success -> w0 before shared epilogue
        0x4318:(0x52800003,0x2a1503e2), # w2 <- original status w21
        0x4320:(0xaa1503e0,0xd503201f)}, # use returned status in w0
        {0x431c:'y700_power_result'})
    av.patch(b, 'c94ae7fce30bbc5292c72e05ca171e6a66eb81e34810020ea3e1d3eed40aa6a1', {
        0x3198:(0xf90003f5,0x2a0003e1), # w1 <- policy result, old log removed
        0x31a8:(0x32000281,0x2a000281)}, # w1 <- report | mode
        {0x2ac:'y700_buttons_descriptor',0x31a4:'y700_power_mode',0x31b0:'y700_power_press'})
    check_layout(s,{0x4230:'mov w0, #0x0',0x4318:'mov w2, w21',0x4320:'nop'})
    check_layout(b,{0x3198:'mov w1, w0',0x31a8:'orr w1, w20, w0'})
    print('PASS Y700Power ARM64 policy/short press and unchanged volume mappings')

if __name__ == '__main__':
    dest = here/'candidate'
    display.build(overlay, dest)
