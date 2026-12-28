# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Synthetic checks of a real builder's record and compiler identity format, not Apple binary tests."""
import argparse
import json
from pathlib import Path
import tempfile
import sys
import bundle as b
from unittest.mock import patch


def exercise(src,root):
    tree=root/'TurnipMetal.bundle'
    u=root/'unsigned.bin'; u.write_bytes(b'compiler input fixture')
    for leaf,data in [(b.I,b.source(src,'driver/Info.plist')),(b.D,b'driver fixture'),(b.C,b'signed compiler fixture'),(b.K,b.identity(u,b.source(src,'shader_abi.h')))]:
        p=tree/leaf;p.parent.mkdir(exist_ok=True,parents=True);p.write_bytes(data)
    sdk=root/'SDKSettings.json';sdk.write_text('{"Version":"26.1"}')
    rec=root/'TurnipMetal.json'; image='sha256:'+'35'*32
    r={'turnipmetal':b.PINS['turnipmetal']['commit'],'mesa':b.PINS['mesa']['commit'],'llvm':'21.1.8','chips':['0x44050001'],
       'gpu_abi':2,'sdk':b.digest(sdk),'image':image,'files':{p.relative_to(tree).as_posix():b.digest(p) for p in tree.rglob('*') if p.is_file()}}
    write=lambda: rec.write_text(json.dumps(r,sort_keys=True))
    write()
    a=argparse.Namespace(bundle=tree,record=rec,record_sha256=b.digest(rec),turnipmetal=src,sdk_settings=sdk,image_id=image,unsigned_compiler=u)
    def reject():
        try: b.verify(a)
        except ValueError: return
        raise AssertionError('mixed candidate accepted')
    # The real production gate refuses even internally consistent fake 26.1.
    reject()
    # Positive/rejection fixture checks exercise only the record/content
    # algorithm with a *private unit-test* substituted expected hash. The CLI
    # has no such option and always uses the official pin.
    with patch.dict(b.PINS['target'],{'settings_sha256':b.digest(sdk)}):
        assert b.verify(a)['file_count']==4
        for key,val in [('turnipmetal','49d06f6'),('mesa','bad'),('llvm','19'),('gpu_abi',True),('chips',[]),('sdk','decoy'),('image','latest')]:
            old=r[key];r[key]=val;write();a.record_sha256=b.digest(rec);reject();r[key]=old
        write();a.record_sha256=b.digest(rec)
        for leaf in [b.C,b.K,b.D]:
            p=tree/leaf;old=p.read_bytes();p.write_bytes(b'other');reject();p.write_bytes(old)
        u.write_bytes(b'unrelated old compiler');reject();u.write_bytes(b'compiler input fixture')
        p=tree/'extra';p.symlink_to(u);reject();p.unlink()
        p.write_text('not in inventory');reject();p.unlink()
        a.record_sha256='00'*32;reject()
    print('PASS synthetic paired manifest and 15 rejection paths (including exact production SDK pin); no signed binary or Apple SDK used')


if __name__=='__main__':
    with tempfile.TemporaryDirectory() as t: exercise(Path(sys.argv[1]),Path(t))
