#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Rebuild the TM03 driver, offline, from the two pinned source trees on Apple Silicon."""
import argparse
import hashlib
import importlib.metadata
import importlib.util
import json
import os
from pathlib import Path
import platform
import re
import shlex
import shutil
import subprocess as sp
import sys
import tempfile

import lab
from display import once

MESA = '410402205e4a54f6b596f30afbfa48903b2a574b'
INPUTS = '016956f60d05b6b896adf43e5d31b48c7e61d2c92388caa2bd0441ea938d2303'
PREPARED = '09dbb04e9a3825c196e33da3f4e3e2ecbb9bba3aa7d78647944a6979025dfb49'
SHADERS = 'c011d2175fd110bda16652c62a0cbe058800eefaf444d1667049aea8574d1f90'
USERLAND = '4a2b8e592b0c227a7bf48e66085403780bc18ba499a8afbd56e7e35d4e2e61c9'
COMPILER = 'f6562328ed68dc2784a3c08f564d678b021994e46e3d25af24dacad757e5f0e5'
ORIGINAL = '58fcd254e0bb24d13e675b7852644fc80c67d210d982a622345386fe05c4040b'
CONTROL = 'f69b06ea81532f934870d94fe90639a00d8401a7c12a044099a0252b97c8864a'
DRIVER = '3c9b9132a62c02c3a2ebaaf401e82879d96cb1316ff7be02214bea4d0419dc0a'

# Adapted from chenyuhao0628/legion-y700-gen4-macos, 83aa233d, patch 06.
# Only resolve the public query. Format-specific image flags, view allocation
# and the framebuffer-only test continue to consult the original stored field.
OLD = '- (MTLTextureUsage)usage { return _shape.usage; }'
NEW = '''- (MTLTextureUsage)usage {
    if (_shape.usage != MTLTextureUsageUnknown) return _shape.usage;
    return MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite |
           MTLTextureUsageRenderTarget | MTLTextureUsagePixelFormatView;
}'''


def check(condition, message):
    if not condition:
        raise ValueError(message)


def adapt(source):
    check(hashlib.sha256(source.encode()).hexdigest() ==
          'b8fd2500b9a3b8a292d0e20973932f6dab971a53ccd93c6158e50dbbb8b50fd5', 'unexpected Texture.mm')
    return once(source, OLD, NEW)


def tree(root):
    result = hashlib.sha256()
    for p in sorted(root.rglob('*')):
        check(not p.is_symlink(), p)
        if not p.is_dir():
            check(p.is_file(), p)
            result.update(p.relative_to(root).as_posix().encode()+b'\0')
            result.update(hashlib.sha256(p.read_bytes()).digest())
    return result.hexdigest()


def sources(work):
    src = work/'upstream'
    src.mkdir()
    inputs = ('tools/build-support/metal_driver.py', 'tools/build-support/metal_backend.py',
              'pins/mesa.lock.toml', 'userland/metal', 'drivers/common/include/SurfacePixels.h',
              'drivers/soc/gpu/'+lab.GPU+'/gpu_abi.h')
    data = sp.check_output(['git','-C',lab.UP,'archive',lab.REV,'--',*inputs])
    sp.run(['tar','-xf','-','-C',src], input=data, check=True)
    check(tree(src)==INPUTS, 'unexpected v0.15 Metal sources')
    return src


def load(root, name):
    spec = importlib.util.spec_from_file_location(name, root/'tools/build-support'/(name+'.py'))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    module.LLVM = Path('/usr/bin')
    return module


def tools(work):
    # Mesa looks for versioned interpreters first. Keep unrelated Python
    # installations and compiler wrappers out of all generator subprocesses.
    folder = work/'bin'
    folder.mkdir()
    for cmd in ('ninja','bison','glslangValidator','zstd'):
        program = shutil.which(cmd)
        check(program, 'missing '+cmd)
        (folder/cmd).symlink_to(Path(program).absolute())
    for name, args in (('python3', []), ('meson', ['-m','mesonbuild.mesonmain'])):
        script = folder/name
        script.write_text('#!/bin/sh\nexec '+shlex.join([sys.executable,*args])+' "$@"\n')
        script.chmod(0o700)
    os.environ.update(PATH=f'{folder}:/usr/bin:/bin:/usr/sbin:/sbin',
                      CC_FOR_BUILD='/usr/bin/clang', CXX_FOR_BUILD='/usr/bin/clang++',
                      OBJC_FOR_BUILD='/usr/bin/clang', AR_FOR_BUILD='/usr/bin/ar')
    check(shutil.which('c++')=='/usr/bin/c++' and
          not any(shutil.which(f'python3.{n}') for n in range(10,17)), 'unexpected system tool selection')


def environment():
    check(platform.system()=='Darwin' and platform.machine()=='arm64', 'native Apple Silicon required')
    sdk = Path(lab.output('xcrun','--sdk','macosx26.5','--show-sdk-path').strip())
    check(lab.output('xcrun','--sdk',sdk,'--show-sdk-version').strip()=='26.5', 'expected SDK 26.5')
    check('clang-2100.5.3.3' in lab.output('/usr/bin/clang','--version'), 'unexpected Apple clang')
    for cmd, version in (('meson','1.10.1'), ('ninja','1.13.2'), ('bison','3.8.2'), ('glslangValidator','16.1.0')):
        check(lab.output(cmd,'--version').splitlines()[0].endswith(version), cmd)
    for name, version in (('Mako','1.3.10'), ('MarkupSafe','3.0.3'), ('PyYAML','6.0.3'), ('packaging','26.0')):
        check(importlib.metadata.version(name)==version, name)
    check(not Path('/usr/bin/ccache').exists(), 'unexpected compiler wrapper')
    os.environ.update(MACOS_SDK=str(sdk), SDKROOT=str(sdk), ZERO_AR_DATE='1', CC='/usr/bin/clang',
                      CXX='/usr/bin/clang++', OBJC='/usr/bin/clang', AR='/usr/bin/ar', CCACHE_DISABLE='1',
                      GIT_NO_LAZY_FETCH='1', GIT_ALLOW_PROTOCOL='', GIT_NO_REPLACE_OBJECTS='1',
                      PYTHONDONTWRITEBYTECODE='1')
    return sdk


def backend(src, sdk, work, store):
    mb = load(src, 'metal_backend')
    check(mb.PIN['commit']==MESA and lab.output('git','-C',store,'cat-file','-t',MESA).strip()=='commit',
          'missing pinned Mesa')
    mb.LINKER = '/usr/bin/ld'
    mesa = work/'mesa'
    check(not mesa.exists() and not (work/'mesa.series').exists(), 'expected clean Mesa staging')
    mb.prepare(store, mesa)
    check(tree(mesa)==PREPARED, 'unexpected prepared Mesa sources')
    print('PASS Mesa series, driver backend, shader and kernel ABI headers', MESA)

    # Use the upstream table generator on both sides. Native Mach-O symbols
    # have the same leading underscore as those in the arm64e cross build.
    def archive(folder, options, cross=None):
        build = mb.Build(mesa, work/folder, options, cross, jobs='4')
        build.prefix = '_'
        build.nm = Path(lab.output('xcrun','-f','llvm-nm').strip())
        build.ar = '/usr/bin/ar'
        target = work/('libs-'+folder)/'common.a'
        return build, build.archive(target, vulkan=bool(cross))

    host, lib = archive('native', ['freedreno-kmds=wsl','buildtype=debugoptimized'])
    header = mb.builtin_shaders(host, lib, work)
    check(lab.digest(header)==SHADERS, 'unexpected serialized shaders or structure sizes')
    cross = mb.darwin_cross(work, sdk)
    # The Linux container uses ccache and llvm-ar. Use CLT directly here.
    text = cross.read_text()
    check(text.count("'/usr/bin/ccache', ")==3, 'unexpected cross compilers')
    cross.write_text(once(text.replace("'/usr/bin/ccache', ", ''), '/usr/bin/llvm-ar', '/usr/bin/ar'))
    _, target = archive('darwin', ['freedreno-kmds=darwin', f'turnip-builtin-shaders={header}',
                                   'buildtype=release','b_ndebug=true'], cross)
    return target, header


def frontend(src, sdk, work, library):
    driver = load(src, 'metal_driver')
    driver.LD, driver.SDK_VERSION = '/usr/bin/ld', '26.5'
    check(driver.SDK == sdk == driver.FLAGS[driver.FLAGS.index('-isysroot')+1], 'driver SDK mismatch')
    source = driver.METAL/'driver/Texture.mm'
    for name in ('legacy','TurnipMetal'):
        if name == 'TurnipMetal':
            source.write_text(adapt(source.read_text()))
        units = driver.compile_units(work/'mesa/include', work/('units-'+name))
        check(len(units)==25, 'incomplete Metal frontend')
        driver.link(units,[library],work/'frameworks',work/name,'-S')
        if name == 'legacy':
            check(lab.digest(work/name)==CONTROL, 'baseline Metal driver differs from the validated native build')
    changed = [p.name for p in units if p.read_bytes()!=(work/'units-legacy'/p.name).read_bytes()]
    check(changed==['Texture.o'], 'unexpected frontend changes')
    return work/'TurnipMetal'


def original(work):
    manifest = (lab.INPUT/'prebuilt-manifest.json').read_bytes()
    check(hashlib.sha256(manifest).hexdigest()==lab.MANIFEST, 'unexpected release manifest')
    meta = json.loads(manifest)['archives']['userland']
    packed = (lab.INPUT/meta['filename']).read_bytes()
    check(len(packed)==meta['bytes'] and hashlib.sha256(packed).hexdigest()==meta['sha256']==USERLAND,
          'unexpected userland archive')
    sp.run(['tar','-xf','-','graphics/'+lab.PLUGIN],input=packed,cwd=work,check=True)
    bundle = work/'graphics'/lab.PLUGIN
    lab.run('codesign','--verify','--strict','--deep',bundle)
    contents = bundle/'Contents'
    # Upstream computes the cache identity before signing the compiler.
    # Verify the shipped identity and signed bytes independently.
    check(lab.digest(contents/'Resources/libAdrenoCompiler.dylib')==COMPILER, 'wrong compiler')
    check((contents/'Resources/compiler.identity').read_bytes().hex()==lab.COMPILER, 'wrong compiler identity')
    binary = contents/'MacOS/TurnipMetal'
    check(lab.digest(binary)==ORIGINAL, 'unexpected original Metal driver')
    return binary


def verify(binary, reference, header):
    check(lab.digest(binary)==DRIVER, 'unexpected TM03 Metal driver')
    lab.run('codesign','--verify','--strict',binary)
    shaders = [bytes(map(int,re.findall(r'\d+',body))) for body in
               re.findall(r'shader_\d+\[\] = \{([^}]+)\}',header.read_text())]
    check(len(shaders)==len(set(shaders))==22, 'incomplete built-in shaders')
    def libraries(path):
        return [row.split(' (')[0] for row in lab.output('otool','-L',path).splitlines()[1:]]
    check(libraries(binary)==libraries(reference), 'unexpected driver libraries')
    for path in (binary, reference):
        data = path.read_bytes()
        check(all(data.count(row)==1 for row in shaders), 'incompatible built-in shaders')
        check('arm64e' in lab.output('file',path) and
              lab.output('xcrun','llvm-nm','-gUj',path).split()==['_OBJC_CLASS_$_TurnipMetalDevice'],
              'unexpected driver exports or architecture')
    print('PASS driver pairing, single public class and 22 built-in shaders')


def publish(binary, dest):
    # Hard-link in the destination directory: even a racing creator wins.
    with tempfile.TemporaryDirectory(dir=dest.parent) as folder:
        tmp = Path(folder)/'TurnipMetal'
        shutil.copyfile(binary,tmp)
        check(lab.digest(tmp)==DRIVER, 'driver changed during publication')
        tmp.chmod(0o755)
        os.link(tmp,dest)


def git_roots(store):
    # A metadata subdirectory also reports an empty --show-prefix.
    args = ('/usr/bin/git','-C',store,'rev-parse','--path-format=absolute')
    meta, common, bare, inside = lab.output(*args, '--git-dir','--git-common-dir',
                                           '--is-bare-repository','--is-inside-work-tree').splitlines()
    check(bare=='true' or inside=='true', 'expected a worktree or bare repository')
    top = Path(meta) if bare=='true' else Path(lab.output(*args,'--show-toplevel').rstrip('\n'))
    check(store.samefile(top), 'specify the root of the Mesa Git store')
    return top, Path(meta), Path(common)


def destination(store, dest):
    check(dest.is_absolute() and dest.resolve()==dest and dest.parent.is_dir() and
          not dest.is_symlink() and not dest.exists(),
          'expected a new external file under an existing directory')
    # resolve() retains the spelling of case aliases on APFS.
    for root in (lab.ROOT, lab.UP, lab.INPUT, *git_roots(store)):
        if root.exists() and any(parent.samefile(root) for parent in dest.parents):
            raise ValueError('driver output inside a read-only input')
    return dest.parent.stat()


def build(store, dest):
    store = store.resolve(strict=True)
    parent = destination(store,dest)
    with tempfile.TemporaryDirectory() as folder:
        work = Path(folder).resolve()
        tools(work)
        sdk = environment()
        reference = original(work)
        src = sources(work)
        library, header = backend(src, sdk, work, store)
        binary = frontend(src, sdk, work, library)
        verify(binary, reference, header)
        check(os.path.samestat(parent,destination(store,dest)), 'output directory changed')
        publish(binary, dest)
    print('PASS rebuilt TM03 Metal driver', DRIVER)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mesa', type=Path, help='local Git store containing '+MESA)
    parser.add_argument('output', type=Path, help='new absolute output file')
    args = parser.parse_args()
    build(args.mesa, args.output)
