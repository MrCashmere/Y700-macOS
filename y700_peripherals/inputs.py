# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Prepare private inputs from a matching extracted vendor tree and a read-only persist backup."""
from pathlib import Path
import argparse, hashlib, sys, os
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here.parent/'y700_sdhc'))
import make_y700_sensor_pack as sensor

def prepare(vendor,persist,out):
    if not __debug__:raise RuntimeError('assertions required')
    if out.resolve().is_relative_to(here.parent):raise ValueError('keep private data outside the repository')
    if not persist.is_file() or not vendor.is_dir():raise ValueError('expected a regular backup and vendor folder')
    out.mkdir(mode=0o700,parents=True,exist_ok=True)
    wave=(vendor/'firmware/haptic_ram.bin').read_bytes()
    if hashlib.sha256(wave).hexdigest()!='84598d2a5130f7fe6bccba5cfbcafa1341d2d5bfe2f7d1361142cb78783ce79d':
        raise ValueError('unrecognized AW86937 firmware')
    blob=sensor.build(vendor/'etc/sensors',persist)
    assert b'bu52053nvx_0.hall.config' in blob and b'/vendor/etc/sensors/config/pakala_bu52053nvx_0.json' in blob
    (out/'erhai-sensors.pack').write_bytes(blob)
    (out/'wave.inc').write_text(','.join(map(str,wave)))
    print('PASS private SSC pack',len(blob),'bytes, AW86937 firmware',len(wave))

if __name__=='__main__':
    os.umask(0o077)
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--vendor',type=Path,required=True)
    parser.add_argument('--persist',type=Path,required=True)
    args=parser.parse_args()
    prepare(args.vendor.resolve(),args.persist.resolve(),here.parents[1]/'peripheral-build/private')
