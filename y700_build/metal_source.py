# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Fetch only the Mesa revision used by the v0.15 Metal pipeline."""
from pathlib import Path
import subprocess as sp
import sys
import tempfile
from fetch import SRC, check
from publication import publish

sys.path.insert(0,str(SRC/'y700_turnipmetal'))
import texture_bundle as bundle

URL = 'https://gitlab.freedesktop.org/mesa/mesa.git'
REF = 'refs/verified/mesa'


def verify(store):
    bundle.independent(store)
    git = ['git','-C',store]
    env = dict(bundle.source_environment(),GIT_ALLOW_PROTOCOL='')
    def read(*args):
        return sp.check_output([*git,*args],env=env,text=True).strip()
    check(read('rev-parse','--is-bare-repository')=='true' and
          store.samefile(read('rev-parse','--absolute-git-dir')), 'wrong Mesa root')
    pin = bundle.driver.MESA
    check(read('rev-parse','--verify',REF)==pin, 'wrong Mesa revision')
    scan = sp.run([*git,'fsck','--no-dangling','--no-reflogs',pin],env=env,
                  stdout=sp.PIPE,stderr=sp.STDOUT,text=True)
    check(scan.returncode==0, 'incomplete Mesa source\n'+scan.stdout)
    sp.run([*git,'archive',pin],stdout=sp.DEVNULL,env=env,check=True)


def prepare(offline):
    dest = bundle.store_path()
    check(dest.resolve()==dest and not dest.is_symlink(), 'indirect Mesa input')
    if not dest.exists():
        check(not offline, 'missing offline Mesa source')
        dest.parent.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
            stage = Path(tmp)/'source.git'
            env = bundle.source_environment()
            sp.run(['git','init','--bare','--quiet',stage],check=True,env=env)
            bundle.independent(stage)
            sp.run(['git','-C',stage,'fetch','--no-write-fetch-head','--depth=1','--no-tags',
                    URL, bundle.driver.MESA+':'+REF],env=env,check=True)
            verify(stage)
            publish(stage,dest)
    else:
        verify(dest)
    print('PASS complete offline Metal source',bundle.driver.MESA)
