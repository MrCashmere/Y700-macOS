#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Run the Metal compute occupancy tests without loading a GPU driver."""
import argparse
import json
import os
from pathlib import Path
import shlex
import subprocess as sp
import sys

HERE = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
for name in ('src', 'mesa', 'native', 'llvm_include', 'out'):
    parser.add_argument(name, type=lambda s: Path(s).resolve())
parser.add_argument('suite', choices=('ir3', 'dispatch', 'syntax', 'variants'))
args = parser.parse_args()
out = args.out
out.mkdir(parents=True, exist_ok=True)
os.environ.update(TMPDIR=str(out), CLANG_MODULE_CACHE_PATH=str(out/'modules'))
metal = args.src/'userland/metal'
driver = metal/'driver'
cxx = '/usr/bin/clang++'
cc = '/usr/bin/clang'
common = ['-O1', '-Wall', '-Werror', '-fvisibility=hidden', '-fsanitize=address,undefined', '-fno-sanitize-recover=all']
includes = ['-I', out, '-I', metal, '-isystem', args.mesa/'include']
sdk = Path(sp.check_output(['xcrun', '--sdk', 'macosx26.5', '--show-sdk-path'], text=True).strip())
common += ['-isysroot', sdk, '-mmacosx-version-min=26.0']
objc = ['-std=c++20', '-fobjc-arc', *includes]


def run(*cmd):
    r = sp.run(cmd, cwd=out)
    if r.returncode:
        print('exit', r.returncode, cmd[0], *[x.name for x in cmd if isinstance(x, Path) and x.is_file()], file=sys.stderr)
        raise SystemExit(r.returncode)


def flags(unit):
    # As in metal_backend.Build.flags. Use generated headers but always read the
    # sources and non-generated headers from the specified patched Mesa tree.
    entries = json.loads((args.native/'compile_commands.json').read_text())
    entry = next(e for e in entries if Path(e['file']).name == unit)
    src = Path(entry['directory'])
    result = []
    for f in shlex.split(entry['command']):
        if f.startswith('-D') or (unit.endswith('.c') and f.startswith('-W')):
            result.append(f)
        elif f.startswith('-I'):
            path = (src/f[2:]).resolve()
            if path == (sdk/'usr/include').resolve():
                # Already selected by -isysroot. Do not put the C headers ahead of libc++.
                continue
            if path.is_relative_to(src):
                path = args.native / path.relative_to(src)
            elif path.is_relative_to(src.parent/'mesa'):
                path = args.mesa / path.relative_to(src.parent/'mesa')
            else:
                raise ValueError(f'unexpected header source: {path}')
            result.extend(['-isystem', path])
    return result


def compiler_flags():
    return ['-std=gnu++20', *flags('tu_shader.cc'), '-isystem', args.llvm_include, *includes]


def section(path, first, after):
    source = path.read_text()
    start = source.index(first)
    license_header = source[:source.index('*/')+2] if source.startswith('/*') else source.splitlines()[0]
    if 'SPDX-License-Identifier:' not in license_header:
        raise ValueError(f'missing source license: {path}')
    origin = f'// Origin: {path.relative_to(args.mesa if path.is_relative_to(args.mesa) else args.src)}'
    where = f'#line {source.count(chr(10), 0, start)+1} "{path}"'
    return '\n'.join([license_header, origin, where, source[start:source.index(after, start)], ''])


def write(name, *chunks):
    (out/(name+'.inc')).write_text(''.join(chunks))


def ir3_objects():
    # Execute the production selection and serialization block verbatim. No
    # LLVM service, Mesa cache, NIR lowering or shader upload is involved.
    code = metal/'compiler/machine_code.cpp'
    write('Shape', section(metal/'compiler/translator.cpp', '        for (int i = 0; i < 3; ++i) info.workgroup_size', '    } else if (entry.stage == shader::Stage::Fragment)'))
    write('Compiled', section(code, 'struct Compiled {', '}  // namespace'))
    write('Choose', section(code, '    const unsigned most =', '\n}\n'))
    tu = args.mesa/'src/freedreno/vulkan/tu_shader.cc'
    write('WaveKey', section(tu, 'void\ntu_shader_key_subgroup_size(', 'void\ntu_shader_key_robustness('))
    init = args.mesa/'src/freedreno/ir3/ir3_compiler.c'
    write('Device', section(init, '   compiler->dev = dev;', '   compiler->bool_type ='))

    sources = ['freedreno/common/freedreno_dev_info.c', 'freedreno/ir3/ir3.c',
               'freedreno/ir3/ir3_compiler.c', 'freedreno/ir3/ir3_reconvergence.c', 'freedreno/ir3/ir3_ra.c',
               'util/ralloc.c', 'util/rb_tree.c', 'util/u_worklist.c', 'util/blob.c']
    objects = []
    for rel in sources:
        unit = args.mesa/'src'/rel
        obj = out/(unit.name+'.o')
        run(cc, '-std=c11', *common, *flags(unit.name), '-c', unit, '-o', obj)
        objects.append(obj)
    probe = out/'occupancy-ir3.o'
    run(cxx, *common, *compiler_flags(), '-c', HERE/'occupancy-ir3.cpp', '-o', probe)
    return [probe, *objects]


def ir3():
    main = out/'ir3-main.cpp'
    main.write_text('// SPDX-License-Identifier: BSD-2-Clause-Patent\nint ir3Checks();\nint main() { return ir3Checks(); }\n')
    run(cxx, *common, '-std=c++20', '-Wl,-dead_strip,-fatal_warnings', main, *ir3_objects(), '-o', out/'ir3')
    run(out/'ir3')


def dispatch():
    header = driver/'Pipeline.h'
    pipe = driver/'Pipeline.mm'
    enc = driver/'ComputeEncoder.mm'
    key = driver/'Compiler.mm'
    write('PipelineTypes', section(header, 'NS_ASSUME_NONNULL_BEGIN', 'struct VertexBuffers'),
          section(header, '@interface AdrenoComputePipeline :', 'NS_ASSUME_NONNULL_END'), 'NS_ASSUME_NONNULL_END\n')
    write('Keys', section(key, 'thread_local uint64_t wantedCodedTextures;', 'void *copyKey('),
          section(key, 'shader::CompileKey compileKey(MTLComputePipelineDescriptor', '// ---- Metal'))
    write('Pipeline', section(pipe, 'class LoadedStage {', '// ---- fixed function state'),
          section(pipe, 'NSString *stageProblem(', '}  // namespace'),
          section(pipe, '// ---- compute pipelines', 'REFUSED_OBJECT(functionHandleWithName:'), '@end\n')
    write('Arguments', section(driver/'Texture.h', 'class Copies {', '@interface AdrenoTexture (Bytes)'),
          section(driver/'Upkeep.h', 'struct Slice {', '// What encoded work needs'))
    write('Stage', section(driver/'Arguments.h', 'NS_ASSUME_NONNULL_BEGIN', 'NS_ASSUME_NONNULL_END'),
          'NS_ASSUME_NONNULL_END\n')
    write('Encoder', section(enc, '#include <algorithm>', '- (void)endEncoding'),
          section(enc, '- (void)refuse:', '- (NSUInteger)getType'),
          section(enc, '- (void)setComputePipelineState:', '- (void)setBuffer:'),
          section(enc, '- (void)setTexture:', '- (void)setTextures:'),
          section(enc, '- (void)setThreadgroupMemoryLength:', '- (void)setStageInRegion:'),
          section(enc, '// ---- dispatching', '// ---- what dispatches reach'), '@end\n')
    # Keep implementation fragments in the main file, like the original .mm.
    fixture = (HERE/'occupancy-dispatch.mm').read_text()
    for stem in ('Pipeline', 'Encoder', 'Keys'):
        marker = f'#include "{stem}.inc"'
        line = (HERE/'occupancy-dispatch.mm').read_text().splitlines().index(marker) + 2
        fixture = fixture.replace(marker, (out/f'{stem}.inc').read_text() + f'\n#line {line} "occupancy-dispatch.mm"')
    (out/'dispatch.mm').write_text(fixture)
    run(cxx, *common, *objc, '-Wextra', '-Wl,-dead_strip,-fatal_warnings', out/'dispatch.mm', *ir3_objects(), '-framework', 'Foundation', '-o', out/'dispatch')
    run(out/'dispatch')


def syntax():
    run(cxx, *compiler_flags(), '-Wall', '-Werror', '-fsyntax-only', metal/'compiler/machine_code.cpp')
    target = ['-isysroot', sdk, '-target', 'arm64e-apple-macos26.0', '-fstack-protector-strong']
    build = [*target, '-Wall', '-Werror', '-O2', '-fvisibility=hidden']
    run(cxx, *compiler_flags(), *build, '-c', metal/'compiler/machine_code.cpp', '-o', out/'machine_code.o')
    for name in ('Compiler', 'Pipeline', 'ComputeEncoder'):
        run(cxx, *objc, *build, '-fno-exceptions', '-c', driver/(name+'.mm'), '-o', out/(name+'.o'))
    consumers = ('ArgumentBuffer', 'BlitEncoder', 'CommandBuffer', 'IndirectCommands', 'ParallelRenderEncoder', 'RenderEncoder')
    run(cxx, *objc, *build, '-fno-exceptions', '-fsyntax-only', *(driver/(name+'.mm') for name in consumers))
    print('PASS native compiler syntax, arm64e compiler and driver objects, Pipeline.h consumers')


def variants():
    for unit in ('pipeline_variants', 'hazards'):
        run(cxx, '-std=c++20', *common, '-Wextra', args.src/f'tests/metal/{unit}.cpp', '-o', out/unit)
        run(out/unit)
        print(f'PASS {unit}')


if __name__ == '__main__':
    globals()[args.suite]()
