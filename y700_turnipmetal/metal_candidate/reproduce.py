#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Origin: yzddmr6/onepluspad-2pro-macos c5dee36, tools/build-support/metal_{backend,compiler,driver}.py
# Copyright (c) 2026 yzddmr6 and contributors.
"""Offline source-pair verification on Apple Silicon. Temporary objects only, no installer or signing."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import os
from pathlib import Path
import runpy
import shlex
import shutil
import subprocess as sp
import sys
import tempfile
import tomllib

import native
import stage
from stage import check, lab, release


def llvm_sources(src, work, sdk, llvm, archives):
    pin = tomllib.loads((src/'pins/metal-compiler.lock.toml').read_text())['llvm']
    libs = runpy.run_path(str(src/'tools/build-support/metal_compiler.py'))['LLVM_LIBRARIES']
    for name, wanted in pin['sha256'].items():
        path = archives / pin['url'].format(name=name).split('/')[-1]
        folder = work/'llvm'/name
        folder.mkdir(parents=True)
        with path.open('rb') as file:
            check(hashlib.file_digest(file, 'sha256').hexdigest() == wanted, 'wrong LLVM archive ' + name)
            file.seek(0)
            sp.run(['tar', '-xJf', '-', '-C', folder, '--strip-components', '1'], stdin=file, check=True)
    target = ['-target', 'arm64e-apple-macos26.0', '-isysroot', str(sdk), '-fstack-protector-strong']
    # Same target and LLVM components as the pinned plug-in. Use the local CLT and the host table generator.
    opts = dict(CMAKE_SYSTEM_NAME='Darwin', CMAKE_SYSTEM_PROCESSOR='arm64', CMAKE_OSX_SYSROOT=sdk,
                CMAKE_BUILD_TYPE='MinSizeRel', CMAKE_C_COMPILER='/usr/bin/clang', CMAKE_CXX_COMPILER='/usr/bin/clang++',
                CMAKE_ASM_COMPILER='/usr/bin/clang', CMAKE_AR='/usr/bin/ar', CMAKE_RANLIB='/usr/bin/ranlib',
                CMAKE_C_FLAGS=shlex.join(target), CMAKE_CXX_FLAGS=shlex.join(target), CMAKE_TRY_COMPILE_TARGET_TYPE='STATIC_LIBRARY',
                LLVM_NATIVE_TOOL_DIR=llvm/'bin', LLVM_TABLEGEN=llvm/'bin/llvm-tblgen',
                LLVM_HOST_TRIPLE='arm64e-apple-darwin25', LLVM_TARGETS_TO_BUILD='')
    for option in ('BUILD_TOOLS', 'INCLUDE_TESTS', 'INCLUDE_UTILS', 'INCLUDE_EXAMPLES', 'INCLUDE_BENCHMARKS', 'INCLUDE_DOCS',
                   'ENABLE_ZLIB', 'ENABLE_ZSTD', 'ENABLE_LIBXML2', 'ENABLE_LIBEDIT', 'ENABLE_LIBPFM', 'ENABLE_ASSERTIONS',
                   'ENABLE_CRASH_OVERRIDES', 'ENABLE_BACKTRACES'):
        opts['LLVM_'+option] = 'OFF'
    out = work/'llvm-build'
    sp.run(['cmake', '-G', 'Ninja', '-S', work/'llvm/llvm', '-B', out, *(f'-D{k}={v}' for k, v in opts.items())], check=True)
    sp.run(['ninja', '-C', out, '-j4', *('LLVM'+n for n in libs)], check=True)
    return target, [out/f'lib/libLLVM{n}.a' for n in libs]


def plugin(src, work, sdk, compiler, lib, target, libraries):
    out = work/'objects'
    out.mkdir()
    inputs = sorted((src/'userland/metal/compiler').glob('*.cpp'))
    flags = [*target, '-std=c++20', '-O2', '-fno-rtti', '-fvisibility=hidden', '-Wall', '-Werror', *compiler.flags().splitlines(),
             '-isystem'+str(work/'llvm/llvm/include'), '-isystem'+str(work/'llvm-build/include')]

    def one(file):
        obj = out/(file.stem+'.o')
        sp.run(['/usr/bin/clang++', *flags, '-c', file, '-o', obj], check=True)
        return obj

    with ThreadPoolExecutor(4) as pool:
        objects = list(pool.map(one, inputs))
    binary = work/'libMetalCompiler.dylib'
    # The identity is defined on pre-sign bytes. These temporary objects are never installed.
    sp.run(['/usr/bin/ld', '-dylib', '-arch', 'arm64e', '-platform_version', 'macos', '26.0', '26.5', '-syslibroot', sdk,
            '-dead_strip', '-S', '-x', '-install_name', '@rpath/'+binary.name, '-exported_symbol', '_MTLCompiler*',
            '-no_adhoc_codesign', '-o', binary, *objects, lib, *libraries, '-lc++', '-lz', '-lSystem'], check=True)
    return binary


def pair(src, work, sdk, mb, header, llvm, archives):
    target, libraries = llvm_sources(src, work, sdk, llvm, archives)
    cross = mb.darwin_cross(work, sdk)
    text = cross.read_text()
    check(text.count("'/usr/bin/ccache', ") == 3 and text.count('/usr/bin/llvm-ar') == 1, 'unexpected cross tools')
    cross.write_text(text.replace("'/usr/bin/ccache', ", '').replace('/usr/bin/llvm-ar', '/usr/bin/ar'))
    opts = ['buildtype=release', 'b_ndebug=true']
    compiler, turnip = native.archive(mb, work, 'target-compiler', ['freedreno-kmds=wsl', *opts], cross=cross)
    binary = plugin(src, work, sdk, compiler, turnip, target, libraries)
    _, backend = native.archive(mb, work, 'target-driver', ['freedreno-kmds=darwin', f'turnip-builtin-shaders={header}', *opts],
                                driver=True, cross=cross)
    device = release.load(src, 'metal_driver')
    device.LD, device.SDK_VERSION = '/usr/bin/ld', '26.5'
    check(device.SDK == sdk == device.FLAGS[device.FLAGS.index('-isysroot') + 1], 'SDK mismatch')
    units = device.compile_units(work/'mesa/include', work/'frontend')
    check(len(units) == 25, 'incomplete driver')
    driver = work/'TurnipMetal'
    device.link(units, [backend], work/'frameworks', driver, '-S')
    names = ['BuildRequestWithSerializedBitcode', 'Create', 'Delete', 'ReleaseReply']
    for path, symbols in [(binary, ['_MTLCompiler'+s for s in names]), (driver, [device.PRINCIPAL])]:
        check('arm64e' in lab.output('file', path), 'wrong target')
        check(lab.output('xcrun', 'llvm-nm', '-gUj', path).split() == symbols, 'unexpected exports')
    key = stage.check_pair(src, work/'mesa', header, binary, driver)
    print('PASS isolated arm64e driver, compiler, identity and cache key', key)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('mesa', 'llvm', 'zstd', 'archives'):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    # Do not let importing the staged build recipes create files in the sealed input tree.
    sys.dont_write_bytecode = True
    store, llvm, zstd, archives = [p.resolve(strict=True) for p in vars(args).values()]
    check(lab.output(llvm/'bin/llvm-config', '--version') == '21.1.8', 'expected LLVM 21.1.8')
    cmake = shutil.which('cmake')
    check(cmake, 'missing cmake')
    with tempfile.TemporaryDirectory() as folder:
        work = Path(folder).resolve()
        release.tools(work)
        (work/'bin/cmake').symlink_to(Path(cmake).resolve())
        sdk = release.environment()
        src = stage.prepare(work)
        mb = release.load(src, 'metal_backend')
        mb.LINKER = '/usr/bin/ld'
        check(mb.PIN['commit'] == release.MESA and lab.output('git', '-C', store, 'cat-file', '-t', release.MESA) == 'commit',
              'missing Mesa')
        mb.prepare(store, work/'mesa')
        spec = stage.manifest()
        check(release.tree(work/'mesa') == spec['prepared'], 'prepared Mesa differs')
        host, lib = native.archive(mb, work, 'native', ['freedreno-kmds=wsl', 'buildtype=debugoptimized'])
        header = mb.builtin_shaders(host, lib, work)
        check(lab.digest(header) == spec['shaders'], 'serialized shaders differ')
        native.gmem(work, host)
        for case in ('ir3', 'dispatch'):
            sp.run([sys.executable, '-B', stage.HERE/'occupancy-test.py', src, work/'mesa',
                    host.directory, llvm/'include', work/('model-'+case), case], check=True)
        native.backend(src, work, mb, host, lib, header)
        native.compiler_lab(src, work, host, lib, llvm, zstd)
        pair(src, work, sdk, mb, header, llvm, archives)


if __name__ == '__main__':
    main()
