# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Pair the rebuilt public texture getter with the unmodified release compiler."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tempfile
import tomllib
from display import ROOT
import texture_driver as driver
from texture_driver import check
import thermal
from y700_build.publication import publish

CACHE = ROOT.parent/'cache'
EXE = 'MacOS/TurnipMetal'
SEAL = '_CodeSignature/CodeResources'
OLD = {
    EXE: driver.ORIGINAL,
    SEAL: 'a227b8892037e7da73c539c39144aa189bdf40836ed321e0a0543b650ce6af2e',
    'Info.plist': 'fb83b483b819201240dd34c246dc4ecc2d67f83c6d8ce631920377c428a39a64',
    'Resources/compiler.identity': 'd3af0192c1a34d28619f93ce1af45606b96a773665d49bddcf5cebe23b103d6a',
    'Resources/libAdrenoCompiler.dylib': driver.COMPILER,
}
NEW = {
    **OLD,
    EXE: '27a6a167c6aedb03132ce395223bd6ab2948c454ea913eb486b971011c038843',
    SEAL: '8787d404a3e83b4719d72c2d24b025e8638424c354f2f0a75369beadb30b3df3',
}


def store_path():
    return CACHE/f'mesa-{driver.MESA}.git'


def driver_path():
    # INPUTS seals the archived Metal tree (including shader ABI and patch series).
    # PREPARED and SHADERS bind the actual Mesa result and serialized shader layout.
    board = tomllib.loads((ROOT/'y700_ci/baseline.toml').read_text())['board']
    version = (ROOT/'VERSION').read_text().strip()
    recipe = hashlib.sha256(Path(driver.__file__).read_bytes()).hexdigest()
    inputs = [board, version, driver.lab.REV, driver.lab.MANIFEST, driver.lab.COMPILER,
              driver.COMPILER, driver.INPUTS, driver.MESA, driver.PREPARED, driver.SHADERS, recipe, driver.DRIVER]
    key = hashlib.sha256(json.dumps(inputs, separators=(',', ':')).encode()).hexdigest()
    return CACHE/f'TurnipMetal-{key}'


def source_environment(parent=None):
    env = dict(os.environ if parent is None else parent)
    for key in ('GIT_DIR','GIT_COMMON_DIR','GIT_WORK_TREE','GIT_OBJECT_DIRECTORY',
                'GIT_ALTERNATE_OBJECT_DIRECTORIES','GIT_SHALLOW_FILE','GIT_GRAFT_FILE','GIT_NAMESPACE'):
        env.pop(key,None)
    env.update(GIT_NO_LAZY_FETCH='1', GIT_NO_REPLACE_OBJECTS='1')
    return env


def independent(store):
    objects = store/'objects'
    check(objects.is_dir() and objects.resolve()==objects, 'missing local Mesa objects')
    for name in ('commondir','objects/info/alternates','objects/info/http-alternates'):
        path = store/name
        check(not path.exists() and not path.is_symlink(), 'shared Mesa storage')
    check(not any(path.is_symlink() for path in objects.rglob('*')), 'indirect Mesa objects')


def cached(env=None):
    path = driver_path()
    check(CACHE.resolve()==CACHE and CACHE.is_dir(), 'prepare the public Metal inputs with pipeline.py fetch')
    check(not path.is_symlink(), 'indirect Metal cache')
    if not path.exists():
        store = store_path()
        independent(store)
        # Keep the compiler toolchain and its private PATH out of the I build.
        child = dict(source_environment(env),GIT_ALLOW_PROTOCOL='')
        sp.run([sys.executable,'-Bu',Path(driver.__file__),store,path],env=child,check=True)
    check(path.resolve()==path and path.is_file() and path.stat().st_nlink==1, 'invalid Metal cache')
    data = path.read_bytes()
    check(hashlib.sha256(data).hexdigest()==driver.DRIVER, 'wrong cached Metal driver')
    return data


def verify(bundle, pins):
    contents = bundle/'Contents'
    check(contents.resolve()==contents and contents.is_dir(), 'indirect Metal contents')
    sp.run(['codesign','--verify','--strict','--deep',bundle],check=True)
    entries = {}
    for file in contents.rglob('*'):
        check(not file.is_symlink(), 'indirect Metal resource')
        if not file.is_dir():
            check(file.is_file() and file.stat().st_nlink==1, 'invalid Metal resource')
            entries[str(file.relative_to(contents))] = hashlib.sha256(file.read_bytes()).hexdigest()
    check(entries==pins, 'unexpected Metal driver, compiler, identity or resource seal')


def install(source, dest):
    # Sign a complete disposable copy, never the release input or nested compiler.
    with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
        bundle = shutil.copytree(source,Path(tmp)/dest.name,symlinks=True)
        verify(bundle, OLD)
        (bundle/'Contents'/EXE).write_bytes(cached())
        sp.run(['codesign','--force','--timestamp=none','--sign','-',bundle],check=True)
        verify(bundle, NEW)
        publish(bundle, dest)
    return dest


def expected(inventory, bundle, archive):
    # A standalone readback starts with the pinned v0.15 comparison tree.
    # Select the two changed digests from the whole-BOOT proof, never from
    # the candidate's own inventory, cache or filename.
    prefix = str(bundle/'Contents')+'/'
    actual = {key[len(prefix):]:v for key,v in inventory.items() if key.startswith(prefix)}
    check(actual==(OLD if archive is not None else NEW), 'wrong reference Metal bundle')
    if archive is None or thermal.historical(archive):
        return inventory
    return {**inventory, prefix+EXE:NEW[EXE], prefix+SEAL:NEW[SEAL]}
