# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Seal/recheck a quiescent, source-only --stage export. No device or build invocation."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import tempfile

NAME='source-inventory.json'

def temporary_stage(*, prefix, parent=None):
    """Create a private stage under the physical parent, including macOS /var aliases."""
    # Resolve the parent before allocation. Never follow links inside staged
    # files to satisfy the board's direct-file and single-link requirements.
    root = Path(tempfile.gettempdir() if parent is None else parent).resolve(strict=True)
    return tempfile.TemporaryDirectory(prefix=prefix, dir=root)


def inventory(tree):
    if not stat.S_ISDIR(tree.lstat().st_mode): raise ValueError('not a plain source directory')
    rows=[]
    def visit(base):
        for p in sorted(base.iterdir(),key=lambda p:p.name):
            rel=p.relative_to(tree).as_posix()
            if rel==NAME: continue
            st=p.lstat()
            if stat.S_ISDIR(st.st_mode):
                rows.append([rel,'dir'])
                visit(p)
            elif stat.S_ISREG(st.st_mode):
                with p.open('rb') as f: digest=hashlib.file_digest(f,'sha256').hexdigest()
                rows.append([rel,'file',st.st_mode & 0o111,st.st_size,digest])
            elif stat.S_ISLNK(st.st_mode):
                # Identify links by their actual text. Never read through them.
                target=os.readlink(p)
                if Path(target).is_absolute() or not (p.parent/target).resolve().is_relative_to(tree.resolve()):
                    raise ValueError('source link leaves export: '+rel)
                rows.append([rel,'link',target])
            else:
                raise ValueError('unexpected source entry: '+rel)
    visit(tree)
    return (json.dumps({'format':'y700-fc-source-tree-v1','entries':rows},ensure_ascii=True,
                       separators=(',',':'))+'\n').encode(),sum(r[1]=='file' for r in rows)

def seal(tree):
    record,count=inventory(tree)
    with (tree/NAME).open('xb') as f: f.write(record)
    return hashlib.sha256(record).hexdigest(),count

def verify(tree,expected):
    if not re.fullmatch('[0-9a-f]{64}',expected): raise ValueError('need the independently captured receipt SHA-256')
    receipt=tree/NAME
    if not stat.S_ISREG(receipt.lstat().st_mode): raise ValueError('not a plain source receipt')
    record=receipt.read_bytes()
    if hashlib.sha256(record).hexdigest()!=expected: raise ValueError('source receipt identity changed')
    fresh,count=inventory(tree)
    if record!=fresh: raise ValueError('source tree differs from export receipt')
    return count

if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('tree',type=Path)
    ap.add_argument('--expect',required=True,help='receipt SHA-256 printed by the trusted staging run')
    a=ap.parse_args()
    try: print('PASS source tree: %d regular files (not an object, install or device proof)'%verify(a.tree,a.expect))
    except (OSError,ValueError,RuntimeError) as e: ap.exit(1,'FAIL: '+str(e)+'\n')
