# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Board-only additions in an isolated, already updated kernel staging tree."""
from pathlib import Path
import json, re, shutil, sys, subprocess as sp
here=Path(__file__).resolve().parent
src=here.parent
sns=src/'y700-macos/drivers/soc/sensors/Sm8750Sensors'

def derived(path,out,changes):
    text=path.read_text()
    for a,b in changes:
        if text.count(a)!=1:raise ValueError(f'{path}: expected one instance of {a}')
        text=text.replace(a,b)
    out.write_text(text)
    return out

def hall(w):
    return derived(sns/'SensorsClient.c',w/'HallClient.c',[
        ('static void changed(', '#include "Hall.h"\nstatic void changed('),
        ('static void reset(ScClient *c)\n{','static void reset(ScClient *c)\n{\n    hall_reset(c);'),
        ('    if (!c->up) return;\n    const uint64_t t = now(c);',
         '    const uint64_t t = now(c);\n    hall_tick(c,t);\n    if (!c->up) return;'),
        ('    if (type < 0 || type >= SC_TYPES) return;',
         '    if (type == -1) { hall_failed(c); return; }\n    if (type < 0 || type >= SC_TYPES) return;'),
        ('if (type < 0) return;','if (type < 0) { hall_next(c,t); return; }'),
        ('const int type = type_of(se.data_type);','if(hall_lookup(c,&se))return;\n    const int type = type_of(se.data_type);'),
        ('type = (int)i;\n    if (type < 0) {c->unexpected++; return;}',
         'type = (int)i;\n    if (type < 0) {if(!hall_event(c,suid,ev))c->unexpected++; return;}')
    ])

def sdk(source,obj):
    inc=Path(sp.check_output(['xcrun','--show-sdk-path'],text=True).strip())/'System/Library/Frameworks/Kernel.framework/Headers'
    sp.run(['/usr/bin/clang++','-target','arm64e-apple-macosx26.0','-std=c++17','-mkernel','-fapple-kext',
            '-fno-c++-static-destructors','-O2','-ffreestanding','-ffixed-x18','-mno-red-zone','-fno-jump-tables',
            '-fno-exceptions','-fno-rtti','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-DKERNEL','-DKERNEL_PRIVATE',
            '-D__APPLE_API_PRIVATE','-D__APPLE_API_UNSTABLE','-isystem',inc,'-c',here/source,'-o',obj],check=True)

def add(k,module,name):
    p=k/module/'objects.json'
    entries=json.loads(p.read_text())
    f=f'/build/native-kexts/{module}/{name}.o'
    if f in entries or not (k/module/(name+'.o')).is_file():raise ValueError(f)
    p.write_text(json.dumps(entries+[f]))

def check_calls(obj):
    code=sp.check_output(['llvm-objdump','-d',obj],text=True)
    if re.search(r'\s(?:blr|br)\s+x\d+',code) or 'blraa' not in code:
        raise ValueError(f'{obj}: missing kernel arm64e call authentication')
    return set(re.findall(r'mov\s+x17, #(\d+)\s+\w+: \w+\s+blraa',code))

def dual_source(dest):
    return derived(src/'y700_dual/dual.c',dest,[
        ('#include "Y700Contract.h"','#include "Y700Contract.h"\nextern void y700_port_status(unsigned,unsigned);'),
        ('    if (!ports.draining || c->stage', '    if(c->stage==Sm8750ContractStatus)y700_port_status(c->connector,flags);\n    if (!ports.draining || c->stage'),
        ('        ports = (typeof(ports)){0};','        { ports = (typeof(ports)){0}; y700_port_status(1,0); y700_port_status(2,0); }')])

def apply(w,k,base):
    def run(*a):sp.run(a,check=True)
    def py(*a):run(sys.executable,'-B',*a)
    def cc(source,obj,flags):
        cpp=source.suffix=='.cpp'
        run('/usr/bin/clang++' if cpp else '/usr/bin/clang','-target','arm64e-apple-macosx26.0',
            '-mkernel','-O2','-ffreestanding','-ffixed-x18','-mno-red-zone','-fno-jump-tables',
            *(['-std=c++17','-fno-rtti','-fno-exceptions','-fno-c++-static-destructors'] if cpp else []),
            '-Wall','-Wextra','-Werror','-Wno-sign-conversion','-Wno-shorten-64-to-32',
            '-I',src/'y700_av','-I',src/'y700-macos/drivers/common/include','-I',w,
            *flags,'-c',source,'-o',obj)
        if b'__mod_init_func' in obj.read_bytes():raise ValueError(obj)
    opts=['-mgeneral-regs-only','-fno-builtin','-I',here]
    buttons=derived(src/'y700_power/buttons.cpp',w/'Buttons.cpp',[
        ('using namespace y700power;', '''using namespace y700power;
static unsigned presses;
extern "C" unsigned y700_power_epoch(){return __atomic_load_n(&presses,__ATOMIC_ACQUIRE);}'''),
        ('    press(report,','    __atomic_add_fetch(&presses,1u,__ATOMIC_RELEASE);\n    press(report,')])
    cc(buttons,k/'ErhaiButtons/Y700Buttons.o',opts+['-I',src/'y700_power','-I',src/'y700-macos/drivers/common/policy/Sm8750Policy'])
    client=k/'Sm8750Sensors/SensorsClient.o'
    expected=check_calls(client)
    cc(hall(w),client,opts+['-I',sns])
    assert len(expected)==5 and check_calls(client)==expected
    cc(here/'panel.cpp',k/'ErhaiBacklight/Y700BL.o',opts)
    touch=derived(src/'y700_native/driver.cpp',w/'Touch.cpp',[
        ('using namespace y7;', '''using namespace y7;
#include "DockTrace.h"
extern "C" {unsigned y700_touch_phase=0;}
extern "C" void y700_controls(),y700_feedback();
extern "C" int y700_covered();'''),
        ('    constexpr unsigned original=115;','    y700_controls();\n    constexpr unsigned original=115;'),
        ('    uint64_t ts=','    y700::TouchDispatch dispatch;\n    if(y700_covered())n=0;\n    uint64_t ts='),
        ('        currentMode=','        y700_feedback();\n        currentMode=')])
    cc(touch,k/'ErhaiTouch/Y700Native.o',opts+['-DY700_BUILTIN','-I',src/'y700_builtin','-I',src/'y700_native'])
    dual=dual_source(w/'Dual.c')
    cc(dual,k/'ErhaiPower/Y700Dual.o',opts)
    import board as dual_board
    dual_board.dwc(w,k)
    dual_board.supply(w,k,cc,opts)
    for mod,unit in [('ErhaiPower','ports'),('ErhaiTouch','feedback')]:
        sdk(unit+'.cpp',k/mod/(unit+'.o'))
        add(k,mod,unit)
    cc(src/'y700_haptics/pulse.cpp',k/'ErhaiTouch/pulse.o',opts+['-I',base/'private'])
    add(k,'ErhaiTouch','pulse')
    run('bash',src/'y700_headset/build.sh',k/'ErhaiAdsp')
    add(k,'ErhaiAdsp','Y700Accessory')
    py(src/'y700_headset/overlay.py',k)
    run('bash',src/'y700_dp/build.sh',w/'dp')
    for obj in (w/'dp').glob('*.o'):check_calls(obj)
    print('PASS sensor callback ABI and authenticated arm64e DP dispatch')
    py(src/'y700_dp/stage.py',w/'dp',k)
    shutil.copytree(base/'camera/native-kexts',k,dirs_exist_ok=True)
    import host_build
    host_build.build(w,k)
