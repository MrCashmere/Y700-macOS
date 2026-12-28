# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Actual FC public C leaf objects for arm64e; no SDK substitutes or driver linkage.

These are the board's existing protocol/algorithm primitives, not another
model's firmware and not proof of full 1.0 kernel integration. Compile using
only Clang builtin freestanding headers and the fixed FC public tree.
"""
from pathlib import Path
import hashlib
import io
import json
import os
import re
import shutil
import struct
import subprocess as sp
import tarfile
from tempfile import TemporaryDirectory

BASE='7fd1e81b41c9795f7cb82776fdac843db0c66813'
GROUPS={
 'common-readonly':['common/fat/FatVolume.c','common/mdt/QcomMdt.c'],
 'audio':['soc/audio/Sm8750Audio/'+n+'.c' for n in ('AudioSequence','Sm8750AudioReach','Sm8750Gpr')],
 'power-protocol':['soc/power/Sm8750Power/'+n+'.c' for n in ('PortEvents','QcomGlink','QcomQmp','QcomQrtr','QcomRpmh','QcomSmem','QcomSmp2p','QrtrPorts')]+['soc/power/protocol/BatteryBattmgr.c'],
 'sensor-pipeline':['soc/sensors/Sm8750Rotate/'+n+'.c' for n in ('AutoRotate','AutoStream')]+['soc/sensors/Sm8750Sensors/'+n+'.c' for n in ('SensorsAddon','SensorsArena','SensorsClient','SensorsFixed','SensorsGuard','SensorsLoad','SensorsOrient','SensorsPack','SensorsPb','SensorsPolicy','SensorsRpc','SensorsSsc','SensorsStream')],
 'usb-firmware-parser':['soc/usb/host/common/Sm8750FirmwareCore.c'],
 'wifi-qrtr':['soc/wifi/Sm8750Wifi/WifiQrtr.c']}
# Explicitly omitted: SDK-dependent glue/loaders, kernel I/O and SCM paths,
# physical firmware/images, authentication/signature/boot modifications.
DIRS=('common/fat','common/mdt','common/include','soc/audio','soc/power/Sm8750Power','soc/power/protocol',
      'soc/sensors','soc/usb/host/common','soc/wifi/Sm8750Wifi')


def digest(p):
    with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()


def build(root,system,out):
    out.mkdir(parents=True,exist_ok=False)
    clang=os.environ.get('CLANG','clang');ar=os.environ.get('LLVM_AR','llvm-ar');nm=os.environ.get('LLVM_NM','llvm-nm')
    env={k:v for k,v in os.environ.items() if k not in ('CPATH','C_INCLUDE_PATH','CPLUS_INCLUDE_PATH','OBJC_INCLUDE_PATH','SDKROOT')}
    resource=Path(sp.check_output([clang,'-print-resource-dir'],text=True,env=env).strip())/'include'
    flags=['-target','arm64e-apple-macos26.0','-std=c11','-ffreestanding','-fno-builtin','-fno-common','-mkernel',
           '-ffixed-x18','-mno-red-zone','-mgeneral-regs-only','-O2','-Wall','-Wextra','-Werror','-nostdinc','-isystem',str(resource)]
    result={'status':'INCOMPLETE','fc_source_base':BASE,'paired_system_pin':sp.check_output(['git','--no-replace-objects','-C',system,'rev-parse','HEAD'],text=True).strip(),
       'compiler':sp.check_output([clang,'--version'],text=True).splitlines()[0],
       'tools':{tool:digest(Path(shutil.which(binary)).resolve()) for tool,binary in [('clang',clang),('llvm-ar',ar),('llvm-nm',nm)]},
       'flags':[f if f!=str(resource) else '<clang-resource>/include' for f in flags],
       'groups':{},'source_licenses':'original per-file SPDX/notice retained; no firmware or Apple SDK'}
    def record(): (out/'peripheral-objects.json').write_text(json.dumps(result,indent=2)+'\n')
    with TemporaryDirectory(prefix='fc-peripheral-primitives-') as temp:
        src=Path(temp)
        paths=sp.check_output(['git','--no-replace-objects','-C',root,'ls-tree','-r','--name-only',BASE,'--',
                   *('y700-macos/drivers/'+d for d in DIRS)],text=True).splitlines()
        # Export public text only from the original fixed Git object; no
        # local user files, tools, firmware, images or private calibration.
        paths=[p for p in paths if '/tests/' not in p and '/Test/' not in p and
               (Path(p).suffix in ('.c','.h','.py','.license','.toml') or Path(p).name in ('LICENSE','NOTICE','UPSTREAM'))]
        paths+=['y700-macos/boards/erhai/board.toml','y700-macos/drivers/soc/wifi/board-header.py']
        data=sp.check_output(['git','--no-replace-objects','-C',root,'archive',BASE,'--',*paths])
        result['public_source_export_sha256']=hashlib.sha256(data).hexdigest()
        with tarfile.open(fileobj=io.BytesIO(data)) as stream:stream.extractall(src,filter='data')
        fc=src/'y700-macos';drivers=fc/'drivers';gen=src/'generated';gen.mkdir()
        board=fc/'boards/erhai/board.toml'
        result['board_toml_sha256']=digest(board)
        for module,header in [('audio','ErhaiAudioBoard.h'),('sensors','ErhaiSensorsBoard.h'),('wifi','ErhaiWifiBoard.h')]:
            script=drivers/'soc'/module/'board-header.py'
            sp.run(['python3','-B',script,board,gen/header],check=True)
        result['board_headers']={p.name:digest(p) for p in sorted(gen.iterdir())}
        inc=[gen,*(drivers/d for d in DIRS),'soc/audio/Sm8750Audio','soc/sensors/Sm8750Sensors','soc/sensors/Sm8750Rotate']
        inc=[p if isinstance(p,Path) else drivers/p for p in inc]
        for group,names in GROUPS.items():
            dst=out/group;dst.mkdir()
            rows={};members=[]
            for name in names:
                p=drivers/name
                obj=dst/(p.stem+'.o');log=dst/(p.stem+'.log')
                cmd=[clang,*flags,*(x for path in inc for x in ('-I',str(path))),'-c',str(p),'-o',str(obj)]
                with log.open('wb') as f:rc=sp.run(cmd,stdout=f,stderr=sp.STDOUT,env=env).returncode
                match=sp.run(['git','--no-replace-objects','-C',system,'show',result['paired_system_pin']+':drivers/'+name],stdout=sp.PIPE,stderr=sp.DEVNULL)
                header='\n'.join(p.read_text(errors='replace').splitlines()[:15]);licenses=re.findall(r'SPDX-License-Identifier: ([^*\n]+)',header)
                if len(licenses)!=1:raise ValueError('public source license not explicit: '+name)
                row={'source':name,'source_sha256':digest(p),'same_as_oneplus_c_source':match.returncode==0 and match.stdout==p.read_bytes(),
                     'source_license':licenses[0].strip(),
                     'exit':rc,'log_sha256':digest(log)}
                if rc:
                    row.update(status='FAIL',error=log.read_text(errors='replace')[:1500])
                else:
                    magic,cpu,sub,kind=struct.unpack_from('<4I',obj.read_bytes())
                    if (magic,cpu,sub&0xffffff,kind)!=(0xfeedfacf,0x0100000c,2,1):raise ValueError('not verified arm64e MH_OBJECT')
                    undef=sp.check_output([nm,'--undefined-only',obj],text=True).splitlines()
                    row.update(status='PASS',bytes=obj.stat().st_size,sha256=digest(obj),undefined_symbols=undef)
                    members.append(obj)
                rows[name]=row
            group_result={'objects':rows}
            if len(members)==len(names):
                lib=dst/('libFC-'+group+'.a')
                sp.run([ar,'rcsD',lib,*members],check=True)
                if sp.check_output([ar,'t',lib],text=True).splitlines()!=[p.name for p in members]:raise ValueError('archive member list differs')
                group_result['archive']={'bytes':lib.stat().st_size,'sha256':digest(lib)}
            else:group_result['archive']='NOT_BUILT; failed member is never omitted'
            result['groups'][group]=group_result;record()
    for name in ('LICENSE','NOTICE'):shutil.copyfile(root/name,out/name)
    shutil.copytree(root/'LICENSES',out/'LICENSES')
    result['status']='PASS' if all(row['status']=='PASS' for g in result['groups'].values() for row in g['objects'].values()) else 'FAIL'
    record()
    print('Public FC non-GPU leaf objects:',{k:sum(x['status']=='PASS' for x in g['objects'].values()) for k,g in result['groups'].items()},flush=True)
    if result['status']!='PASS':raise RuntimeError('one or more public leaf compile lanes failed; inspect exact receipt')
