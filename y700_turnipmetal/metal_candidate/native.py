# SPDX-License-Identifier: BSD-2-Clause-Patent
# Origin: yzddmr6/onepluspad-2pro-macos c5dee36, tests/metal/{compiler/build,backend/run}.py
# Copyright (c) 2026 yzddmr6 and contributors.
"""Darwin host tests over the candidate. All driver calls are to the upstream fake kernel or software Vulkan."""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import os
import runpy
import shlex
import subprocess as sp
import sys

from selected_nir import selected_nir
from stage import HERE, check, lab


def archive(mb, work, name, options, *, driver=False, cross=None):
    build = mb.Build(work/'mesa', work/name, options, cross, jobs='4')
    build.nm = Path(lab.output('xcrun', '-f', 'llvm-nm').strip())
    build.ar = '/usr/bin/ar'
    build.prefix = '_'
    lib = build.archive(work/(name+'-libs')/'common.a', vulkan=driver)
    return build, lib


def flags(build, like):
    entries = json.loads((build/'compile_commands.json').read_text())
    command = next(c['command'] for c in entries if c['file'].endswith('/'+like))
    # Avoid putting the C SDK's include path before libc++.
    return ['-isystem'+str((build/f[2:]).resolve()) if f.startswith('-I') else f
            for f in shlex.split(command) if f.startswith(('-I', '-D')) and not f.startswith('-I/Library/Developer/')]


def compile_units(files, work, args):
    work.mkdir()

    def one(p):
        obj = work/(p.stem+'.o')
        sp.run(['/usr/bin/clang++', '-std=gnu++20', '-O1', '-fno-rtti', '-fvisibility=hidden', '-Wall', '-Werror',
                *args, '-c', p, '-o', obj], check=True)
        return obj

    with ThreadPoolExecutor(4) as pool:
        return list(pool.map(one, files))


def gmem(work, host):
    text = (work/'mesa/src/freedreno/vulkan/tu_clear_blit.cc').read_text()
    a = text.index('template <chip CHIP>\nstatic void\nr3d_src_load(')
    b = text.index('template <chip CHIP>', text.index('r3d_src_sysmem_load(', a))
    (work/'Gmem.inc').write_text(text[a:b])
    cmd = (work/'mesa/src/freedreno/vulkan/tu_cmd_buffer.cc').read_text()
    start = cmd.index('      (cmd->state.index_size == 0xff ?')
    (work/'Index.inc').write_text(cmd[start:cmd.index('      CP_DRAW_INDX_OFFSET_0_VIS_CULL(', start)])
    sp.run(['/usr/bin/clang++', '-std=gnu++20', '-O1', '-Wall', '-Werror', '-fsanitize=address,undefined',
            '-fno-sanitize-recover=all', '-I', work, *flags(host.directory, 'tu_clear_blit.cc'),
            HERE/'Gmem.cpp', '-o', work/'gmem'], check=True)
    sp.run([work/'gmem'], check=True)


def compiler_lab(src, work, host, lib, llvm, zstd):
    test = src/'tests/metal/compiler'
    metal = src/'userland/metal'
    options = [*flags(host.directory, 'tu_shader.cc'), '-I'+str(metal), '-isystem'+str(llvm/'include')]
    files = [*sorted((metal/'compiler').glob('*.cpp')), test/'translate.cpp', HERE/'NirProbe.cpp', HERE/'Corners.cpp']
    objects = compile_units(files, work/'translator', options)
    selected_nir(metal, work)
    objects += compile_units([HERE/'SelectedNir.cpp'], work/'selection', [*options, '-I'+str(work), '-I'+str(metal/'compiler')])
    names = runpy.run_path(str(src/'tools/build-support/metal_compiler.py'))['LLVM_LIBRARIES']
    libs = [llvm/f'lib/libLLVM{name}.a' for name in names]
    sp.run(['/usr/bin/clang++', '-dynamiclib', '-Wl,-dead_strip', '-o', work/'compiler.so', *objects, lib, *libs,
            '-L'+str(zstd/'lib'), '-lzstd', '-lz', '-lm', '-ldl', '-lpthread'], check=True)
    # Lavapipe runs serialized NIR against CPU memory. Never load the system Vulkan ICD.
    build = work/'software'
    software = 'src/gallium/targets/lavapipe/libvulkan_lvp.dylib'
    options = runpy.run_path(str(test/'build.py'))['OPTIONS']
    opts = [x for x in options if not x.startswith(('vulkan-drivers=', 'freedreno-kmds='))]
    opts += ['vulkan-drivers=swrast', 'display-info=disabled', 'xlib-lease=disabled']
    env = dict(os.environ, PATH=str(llvm/'bin') + os.pathsep + os.environ['PATH'])
    sp.run(['meson', 'setup', '--wrap-mode=nodownload', build, work/'mesa', *('-D'+x for x in opts)], env=env, check=True)
    sp.run(['ninja', '-C', build, '-j4', software], env=env, check=True)
    objects = compile_units([test/'gpu.cpp', metal/'compiler/simdgroups.cpp'], work/'software-bridge', flags(build, 'lvp_device.c'))
    commands = lab.output('ninja', '-C', build, '-t', 'commands', software).splitlines()
    line = shlex.split(commands[-1])
    check(line[line.index('-o')+1] == software, 'unexpected Lavapipe link')
    line[line.index('-o')+1] = str(work/'gpu.so')
    sp.run([*line, *objects], cwd=build, check=True)
    env.update(METAL_COMPILER_LAB=str(work), LLVM_AS=str(llvm/'bin/llvm-as'), PYTHONPATH=str(HERE),
               DYLD_LIBRARY_PATH=str(zstd/'lib') + os.pathsep + str(llvm/'lib'))
    for tests in (['discover', '-v'], ['-v', 'conformance']):
        sp.run([sys.executable, '-B', '-m', 'unittest', *tests], cwd=test, env=env, check=True)


def backend(src, work, mb, host, lib, header):
    here = src/'tests/metal/backend'
    options = ['freedreno-kmds=darwin', f'turnip-builtin-shaders={header}', 'buildtype=debugoptimized',
               'cpp_args=-I'+str(here/'include'), 'b_sanitize=address,undefined', 'b_lundef=false']
    driver, archive_file = archive(mb, work, 'host-driver', options, driver=True)
    libraries = ['-Wl,-dead_strip', '-lz', '-lm', '-ldl', '-lpthread']
    shaders = work/'shaders'
    shaders.mkdir()
    mb.run('c++', host.compile(here/'shaders.cpp', 'tu_shader.cc', work/'shaders.o'), lib, *libraries,
           '-o', work/'compile-shaders')
    mb.run(work/'compile-shaders', shaders)
    objects = [driver.compile(here/name, 'device.cc', work/(name+'.o'), '-I'+str(here), '-fexceptions')
               for name in ('backend_test.cpp', 'fake_kernel.cpp')]
    counter = work/'ThreadCount.o'
    mb.run('c++', '-std=c++20', '-Wall', '-Werror', '-fsanitize=address,undefined', '-c', HERE/'ThreadCount.cpp', '-o', counter)
    objects.append(counter)
    exe = work/'backend-test'
    mb.run('c++', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', *objects, archive_file, *libraries, '-o', exe)
    check('IOKit.framework' not in lab.output('/usr/bin/otool', '-L', exe), 'expected fake IOKit only')
    mb.run(exe, shaders, env=dict(os.environ, ASAN_OPTIONS='halt_on_error=1', UBSAN_OPTIONS='halt_on_error=1'))
