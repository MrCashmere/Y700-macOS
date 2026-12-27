# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Prepare isolated Metal sources. No release bundle, installation, signing or production cache access."""
from pathlib import Path
import hashlib
import json
import os
import subprocess as sp
import sys
import tomllib

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE.parent), str(HERE.parents[1])]
import lab
import texture_driver as release
from texture_driver import check
from texture_bundle import source_environment

SHADER_ABI = 'f36845d462fedd1989b00cdadbbd9157d88799467c26c0e1b083ea006372d9f6'
GPU_ABI = '5ce0dc5e5cb080daf81a39b51621ba9bfb19d9c7716497cb9704b3f04255d078'
RECIPE = '29fbd92957be6e1dbe1e63c8ba4637681cb3ea716da9b9c07c20565dba5c5615'
LLVM = '7dde066cbaa52dd8873735141c26c55f9b979650eafa91232972e8254eb87d79'
TESTS = '239571cee684683991aa09a15969f5d30136bf7d0a750a42f2b73b8c519be828'


def manifest():
    return tomllib.loads((HERE/'series.toml').read_text())


# The stage channel shares varyings between keys and replies. 18df906 adds the LLVM
# optimization libraries. Verify both input and output, including the ABI bytes.
PAIRED_ABI = '00893d5180e1f33164e356c9717c87e6dd14928f3e4dee993423816e40032d44'
PAIRED_RECIPE = 'd01fb646c5ca8d9dae0c7388079182bfef3fe6b50fb67f3c53be30f1b3bf8804'


def abi(src, *, original=False):
    for name, digest in [('userland/metal/shader_abi.h', SHADER_ABI if original else PAIRED_ABI),
                         (f'drivers/soc/gpu/{lab.GPU}/gpu_abi.h', GPU_ABI),
                         ('tools/build-support/metal_compiler.py', RECIPE if original else PAIRED_RECIPE),
                         ('pins/metal-compiler.lock.toml', LLVM)]:
        check(lab.digest(src/name) == digest, 'incompatible compiler input ' + name)


def mesa_patch(file, digest):
    # The repository has no trailing whitespace. Restore git-format-patch
    # context markers and verify the original bytes before calling prepare().
    body = file.read_bytes()
    # The mail signature in 0024 ends with a space, like a blank context line.
    if file.name.startswith('0024-') and body.endswith(b'\n--\n2.43.0\n'):
        body = body.removesuffix(b'--\n2.43.0\n') + b'-- \n2.43.0\n'
    preamble, separator, changes = body.partition(b'\n@@ ')
    check(separator and not file.is_symlink(), 'bad Mesa patch')
    lines = [b' \n' if line == b'\n' else line for line in changes.splitlines(keepends=True)]
    data = preamble + separator + b''.join(lines)
    check(hashlib.sha256(data).hexdigest() == digest, 'wrong Mesa input ' + file.name)
    return data


def prepare(work):
    """Accept a fresh scratch directory and the existing clean v0.15 checkout only."""
    if not __debug__:
        raise ValueError('assertions required')
    lab.require_upstream()
    src = release.sources(work)
    env = source_environment()
    env['GIT_ALLOW_PROTOCOL'] = ''
    data = sp.check_output(['git', '-C', lab.UP, 'archive', lab.REV, '--', 'tools/build-support/metal_compiler.py',
                            'pins/metal-compiler.lock.toml', 'tests/metal'], env=env)
    sp.run(['tar', '-xf', '-', '-C', src], input=data, check=True)
    abi(src, original=True)
    check(release.tree(src/'tests/metal') == TESTS, 'unexpected Metal tests')
    # Preserve the Y700 public .usage fix. Its source guard applies to the original file.
    tex = src/'userland/metal/driver/Texture.mm'
    tex.write_text(release.adapt(tex.read_text()))
    spec = manifest()
    mesa = src/'userland/metal/mesa'
    series = mesa/'series'
    for entry in spec['steps']:
        name, digest = entry['file'], entry['sha256']
        check(Path(name).name == name and name.endswith('.patch'), 'bad patch path')
        if entry.get('mesa'):
            target = mesa/name
            license_file = (HERE/'mesa'/name).with_suffix('.patch.license')
            check(license_file.read_bytes() == b'SPDX-License-Identifier: MIT\n', 'missing Mesa license')
            check(not target.exists() and name not in series.read_text(), 'duplicate Mesa patch')
            target.write_bytes(mesa_patch(HERE/'mesa'/name, digest))
            target.with_suffix('.patch.license').write_bytes(license_file.read_bytes())
            series.write_text(series.read_text() + name + '\n')
        else:
            patch = HERE/name
            check(not patch.is_symlink() and lab.digest(patch) == digest, 'unexpected Metal overlay ' + name)
            sp.run(['git', 'apply', '--whitespace=error', '-'], cwd=src, input=patch.read_bytes(), env=env, check=True)
    abi(src)
    check(release.tree(src) == spec['sources'], 'candidate source manifest differs')
    return src


def check_pair(src, prepared, header, compiler, driver):
    """Check both binaries against the independently recorded build, then derive the cache partition."""
    spec = manifest()
    abi(src)
    check(release.tree(src) == spec['sources'] and release.tree(prepared) == spec['prepared'],
          'candidate build tree mismatch')
    for key, path in (('shaders', header), ('compiler', compiler), ('driver', driver)):
        check(not path.is_symlink() and lab.digest(path) == spec[key], 'unexpected candidate ' + key)
    identity = release.load(src, 'metal_driver').compiler_identity(compiler).hex()
    check(identity == spec['identity'] and identity != lab.COMPILER, 'candidate compiler identity mismatch')
    meta = tomllib.loads((lab.ROOT/'y700_ci/baseline.toml').read_text())
    key = ['metal-candidate', meta['board'], (lab.ROOT/'VERSION').read_text().strip(), lab.REV,
           release.INPUTS, release.MESA, PAIRED_ABI, PAIRED_RECIPE, GPU_ABI, lab.digest(HERE/'series.toml'), identity, spec['driver']]
    return hashlib.sha256(json.dumps(key, separators=(',', ':')).encode()).hexdigest()
