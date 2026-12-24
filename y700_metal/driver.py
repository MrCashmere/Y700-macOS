# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Pin the upstream tree, the Y700 changes and the standalone plugin layout."""
import hashlib
from pathlib import Path
import subprocess as sp
import tempfile

root = Path(__file__).resolve().parent
src = root / 'native-metal'
commit = '1051572d4bfa74392c88fd4aa8f4db662156150e'
tree = '12947f04248bdfee3da5d79f1e3e1ad3878f2405'
url = 'https://github.com/BapiGso/NativeMetal.git'
patch = root / 'OP1.patch'
shader = 'objc/NativeAdrenoMetalV2/nm_ycbcr_2p_metallib.h'
shader_repo = 'https://github.com/deanu/NativeMetal-A830.git'
shader_commit = '79a78a9dbb47d3addc20ba3a8b2ee73a45694ce2'
shader_sha = 'c6b31a7107ef2decae40405065158af201017149baffb2953d38b6cd815144df'
extensions = 'System/Library/Extensions/'
bundle = 'NativeAdrenoMetal.bundle'
marker = 'NativeAdrenoMetal.publish'
contents = bundle + '/Contents/'
plugin = contents + 'MacOS/NativeAdrenoMetal'
legacy = extensions + contents + 'MacOS/libvulkan_freedreno.dylib'
required = {marker, plugin, contents+'Info.plist', contents+'Resources/gpu-build.json',
            contents+'_CodeSignature/CodeResources'}
suite_sha = 'b82e93f7b1fba8a8d76f59335d4d4f5afb7cda8303718ec244ba3bd26e7005c6'


def notices():
    data = (root/'NOTICES.md').read_bytes()
    if hashlib.sha256(data).hexdigest() != 'd54a6c837285dc5f2c309c025457bcb3048baa08def6c53c07b11b0b7ae99765':
        raise ValueError('license digest mismatch')
    return data


def git(repo, *args):
    return sp.check_output(['git', '-C', repo, *args])


def shader_input():
    # The donor only supplies this shader as precompiled AIR. Keep it external.
    donor = root/'deanu'
    override = root/'inputs'/Path(shader).name
    if override.is_file():
        data = override.read_bytes()
    elif (donor/'.git').is_dir():
        data = git(donor, 'show', f'{shader_commit}:{shader}')
    else:
        with tempfile.TemporaryDirectory(dir=root, prefix='.op1-') as tmp:
            git(tmp, 'init', '--bare', '-q')
            git(tmp, 'fetch', '--quiet', '--no-tags', '--depth=1', shader_repo, shader_commit)
            data = git(tmp, 'show', f'{shader_commit}:{shader}')
    if hashlib.sha256(data).hexdigest() != shader_sha:
        raise ValueError('unexpected upstream YCbCr shader')
    return data


def verify(repo):
    if repo.is_symlink() or not (repo/'.git').is_dir():
        raise ValueError('expected independent driver checkout')
    if git(repo, 'rev-parse', 'HEAD', 'HEAD^{tree}').decode().split() != [commit, tree]:
        raise ValueError('unexpected upstream revision')
    if git(repo, 'ls-files', '--others', '--exclude-standard'):
        raise ValueError('untracked driver sources')
    header = repo/shader
    if header.is_symlink() or hashlib.sha256(header.read_bytes()).hexdigest() != shader_sha:
        raise ValueError('unexpected local YCbCr shader')
    if git(repo, 'diff', '--binary', 'HEAD', '--', '.', f':(exclude){shader}') != patch.read_bytes():
        raise ValueError('driver does not match OP1.patch')
    if (repo/'LICENSE').read_bytes() not in notices():
        raise ValueError('missing upstream license')
    # gpu-build.json covers the full local diff, including the pinned AIR input.
    return hashlib.sha256(git(repo, 'diff', '--binary', 'HEAD')).hexdigest()


def checkout(repo):
    # Build a fresh tree first. Never overwrite an existing developer checkout.
    repo.mkdir()
    git(repo, 'init', '-q')
    local = root/'bapi'
    git(repo, 'fetch', '--quiet', '--no-tags', '--depth=1',
        str(local) if (local/'.git').is_dir() else url, commit)
    git(repo, 'checkout', '-q', '--detach', commit)
    git(repo, 'apply', '--check', '--whitespace=error', patch)
    git(repo, 'apply', '--intent-to-add', '--whitespace=error', patch)
    with (repo/shader).open('xb') as out:
        out.write(shader_input())
    git(repo, 'add', '--intent-to-add', '--', shader)
    verify(repo)


if __name__ == '__main__':
    import argparse
    cli = argparse.ArgumentParser()
    cli.add_argument('mode', choices=('prepare', 'check', 'replay'))
    mode = cli.parse_args().mode
    if mode == 'replay' or (mode == 'prepare' and not src.exists()):
        with tempfile.TemporaryDirectory(dir=root, prefix='.op1-') as tmp:
            repo = Path(tmp)/'checkout'
            checkout(repo)
            if mode == 'prepare':
                repo.rename(src)
    if mode != 'replay':
        verify(src)
    print('PASS', mode, commit, hashlib.sha256(patch.read_bytes()).hexdigest())
