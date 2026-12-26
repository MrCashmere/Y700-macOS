#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Verify artifacts independently of source staging. Never open a camera."""
import hashlib
import json
from pathlib import Path
import plistlib
import re
import subprocess
import sys


def require(condition, message):
    if not condition:
        raise ValueError(message)


out = Path(sys.argv[1]).resolve()
cam = out / 'src/drivers/soc/camera'
native = out / 'native-kexts'
kext = native / 'Sm8750Camera'
source = out / 'src/userland/camera-extension/ErhaiCameraExtension.m'
spec = json.loads((native / 'Sm8750Camera.json').read_text())
require(spec['libraries']['org.erhai.driver.Backlight'] == '1.0.0', 'missing SE10 provider')
require(spec['libraries']['org.erhai.driver.Sm8750Gpu'] == '1.0.0', 'missing shared lock provider')
require(hashlib.sha256((cam / 'EldenTables.h').read_bytes()).hexdigest() ==
        'e0eafbec6f23967926aea88bfb3362105fb739201b838eba96779a82c1db6a59', 'register sequence mismatch')
for name in json.loads((kext / 'objects.json').read_text()):
    obj = kext / Path(name).name
    require('arm64e' in subprocess.check_output(['file', str(obj)], text=True), f'{obj}: architecture')
obj = kext / 'Sm8750Camera.o'
# Darwin arm64e signs LR automatically. Explicit branch protection can add
# a second PAC instruction. Also compare the vtable distances with v0.14.0:
# iOS object platform alone would drop the macOS reserved virtual methods.
machine = obj.read_bytes()
calibrated = (cam / 'EldenOptics.h').is_file()
marker = b'Y700LiveCalibration'
require((marker in machine) == calibrated, 'camera driver calibration mismatch')
pac = bytes.fromhex('7f2303d5')
require(pac in machine and pac + pac not in machine, 'unexpected arm64e return signing')
require(b'__mod_term_func' not in machine, 'kernel cannot unload static objects')
vt = {}
for line in subprocess.check_output(['/usr/bin/nm', '-n', str(obj)], text=True).splitlines():
    fields = line.split()
    if len(fields) == 3 and fields[2].startswith('__ZTV'):
        vt[fields[2]] = int(fields[0], 16)
order = [vt[s] for s in ('__ZTV12Sm8750Camera', '__ZTVN12Sm8750Camera9MetaClassE',
                         '__ZTV22Sm8750CameraUserClient', '__ZTVN22Sm8750CameraUserClient9MetaClassE')]
require([b-a for a,b in zip(order,order[1:])] == [0x898,0x118,0x9a8], 'wrong IOKit vtable layout')
symbols = subprocess.check_output(['/usr/bin/nm', '-u', str(obj)], text=True).splitlines()
require('_y700_camera_pmic' in symbols and '_pmap_valid_address' in symbols, 'missing PMIC or DMA validation')
require(not any(v in obj.read_bytes() for v in (b'SC1300CS', b'SC820CS', b'gpio115/116')), 'old sensor present')
su = (kext / 'Sm8750Camera.su').read_text().splitlines()
largest = max(int(line.split('\t')[-2]) for line in su)
require(largest <= 6144, f'excessive kernel frame {largest}')
ids = re.findall(r'initWithUUIDString:@"([0-9A-F-]+)"', source.read_text())
require(len(ids) == len(set(ids)) == 4, 'non-unique CMIO device and stream IDs')
require(source.read_text().count('[_provider addDevice:') == 2, 'missing CMIO device')
for rel in ('usr/local/bin/erhai-camera', 'Applications/ErhaiCamera.app/Contents/MacOS/ErhaiCamera',
            'usr/local/libexec/ErhaiCameraExtension.systemextension/Contents/MacOS/ErhaiCameraExtension'):
    binary = out / 'install' / rel
    require('arm64e' in subprocess.check_output(['file', str(binary)], text=True), f'{rel}: architecture')
    require((marker in binary.read_bytes()) == calibrated, f'{rel}: calibration mismatch with driver')
    follows = calibrated and binary.name == 'ErhaiCameraExtension'
    for key in (b'ErhaiTouchHID', b'erhai-touch-rotation'):
        require((b'\0'+key+b'\0' in binary.read_bytes()) == follows, f'{rel}: wrong rotation reader')
    if follows:
        imports = subprocess.check_output(['/usr/bin/nm','-uj',binary],text=True).splitlines()
        require('_IORegistryEntryCreateCFProperty' in imports and '_CFNumberIsFloatType' in imports,
                'missing display angle read or type check')
    entitlements = plistlib.loads(subprocess.check_output(
        ['/usr/bin/codesign', '-d', '--entitlements', ':-', str(binary)], stderr=subprocess.DEVNULL))
    require(entitlements.get('org.erhai.camera.client') is True, f'{rel}: entitlement')
    require('com.apple.security.get-task-allow' not in entitlements, f'{rel}: debug entitlement')
print(f'PASS arm64e KC inputs, largest static stack frame {largest} bytes, dual CMIO, signed clients')
