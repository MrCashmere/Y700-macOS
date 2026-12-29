# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Direct, bounded CPU replay of Mesa's real nir_opt_copy_prop_vars pass (Linux).
Offline, local checkouts only. The two test binaries use the same library flags."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import statistics
import subprocess as sp
import sys
import tomllib

HERE = Path(__file__).resolve().parent
PINS = tomllib.loads((HERE.parent / 'inputs.toml').read_text())
LIBS = ['src/compiler/nir/libnir.a', 'src/compiler/libcompiler.a',
        'src/util/libmesa_util.a', 'src/util/blake3/libblake3.a',
        'src/c11/impl/libmesa_util_c11.a']
SETTINGS = ['gallium-drivers=', 'vulkan-drivers=', 'platforms=', 'glx=disabled',
            'egl=disabled', 'glvnd=disabled', 'gbm=disabled', 'opengl=false',
            'gles1=disabled', 'gles2=disabled', 'llvm=disabled', 'spirv-tools=disabled',
            'build-tests=false', 'tools=', 'libunwind=disabled', 'zstd=disabled',
            'buildtype=release']

def measure(before, after, out):
    results = {}
    for elements, branches in [(32, 0), (128, 16), (512, 64), (3000, 800)]:
        key = f'{elements}x{branches}'
        samples = {'old': [], 'new': []}
        identity = set()
        for index in range(3):
            # Alternate order rather than measure the optimized process only on a hot machine.
            pair = [('old', before), ('new', after)]
            for label, binary in (pair if index % 2 == 0 else pair[::-1]):
                dest = out / f'{key}-{label}-{index}.nir'
                row = json.loads(sp.check_output([binary.resolve(), str(elements), str(branches),
                                                   dest], text=True))
                if row['serialized_bytes'] != dest.stat().st_size:
                    raise RuntimeError('partial serialized shader')
                identity.add((dest.stat().st_size, hashlib.sha256(dest.read_bytes()).hexdigest()))
                samples[label].append(row['peak_rss_kib_through_pass'])
        if len(identity) != 1:
            raise RuntimeError(key + ': serialized NIR differs')
        n, h = identity.pop()
        results[key] = dict(samples, serialized_bytes=n, sha256=h)
        print(key, results[key], flush=True)
    big = results['3000x800']
    if statistics.median(big['old']) <= statistics.median(big['new']):
        raise RuntimeError('no measured peak RSS improvement for large shader')
    (out / 'nir-comparison.json').write_text(json.dumps(results, indent=2) + '\n')
    return results

def build(mesa, turnip, out):
    for repo,key in [(mesa,'mesa'),(turnip,'turnipmetal')]:
        if not repo.is_dir(): raise ValueError('need existing local public source directory')
        sp.run(['git', '-C', repo, 'cat-file', '-e', PINS[key]['commit']+'^{commit}'],check=True)
    # Never change the caller's input checkouts or use uncommitted input files.
    m, t, b = out / 'mesa', out / 'turnip', out / 'build'
    for src,dest,k in [(mesa,m,'mesa'),(turnip,t,'turnipmetal')]:
        sp.run(['git','clone','--local','--no-checkout',src.resolve(),dest], check=True)
        sp.run(['git','-C',dest,'checkout','--detach',PINS[k]['commit']],check=True)
    patches = [t/'mesa'/line.strip() for line in (t/'mesa/series').read_text().splitlines()
               if line.strip() and not line.lstrip().startswith('#')]
    sp.run(['git','-C',m,'apply','--whitespace=nowarn',*patches,
            HERE.parent/'9001-fc-empty-work.patch'],check=True)
    # With every GPU driver disabled Meson would otherwise build only a NIR stub.
    # This switch is applied to BOTH test builds. No pass source changes here.
    feature = m / 'meson.build'
    old = 'with_gfx_compute = [\n'
    contents = feature.read_text()
    if contents.count(old) != 1: raise ValueError('unexpected Mesa build gate')
    feature.write_text(contents.replace(old,'with_gfx_compute = [true,\n'))
    sp.run(['meson','setup','--wrap-mode=nodownload',b,m,*['-D'+x for x in SETTINGS]],check=True)
    manifest = json.loads((HERE/'manifest.json').read_text())
    for label in ('before','after'):
        if label == 'after':
            proposed = sorted(HERE.glob('005[89]-*.patch'))
            if len(proposed) != 2 or any(hashlib.sha256(f.read_bytes()).hexdigest() !=
                                           manifest['payloads'][f.name] for f in proposed):
                raise ValueError('patch list or content differs')
            sp.run(['git','-C',m,'apply',*proposed],check=True)
        sp.run(['ninja','-C',b,'-j4',*LIBS],check=True)
        sp.run([sys.executable,HERE/'nir-link.py',b,out/label],check=True)
    return out/'before',out/'after'

if __name__ == '__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--mesa', type=Path,required=True)
    parser.add_argument('--turnipmetal',type=Path,required=True)
    parser.add_argument('--out',type=Path,required=True,help='new directory')
    args=parser.parse_args()
    out=args.out.resolve();out.mkdir(parents=True,exist_ok=False)
    measure(*build(args.mesa,args.turnipmetal,out),out)
