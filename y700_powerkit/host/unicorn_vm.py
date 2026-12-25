# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Build a temporary ARM64 Unicorn for USB tests on an Apple Silicon VM."""
import argparse
import hashlib
import os
from pathlib import Path
import platform
import shutil
import subprocess as sp
import sys
import tempfile


RELEASE = 'unicorn-2.1.4'
ARCHIVE_SHA256 = '00567a70e323f749b419cd86bee4f9115beab7ebba32194581c090cbb7c59cff'
TREE_SHA256 = 'bb7a829cbb0d156731c2714573b1da6da33893bd7b0e1e74d2e747f37eaefd74'
PYTHON = '/usr/bin/python3'


def cacheline(override):
    result = sp.run(['/usr/sbin/sysctl', '-n', 'hw.cachelinesize'],
                    text=True, capture_output=True)
    measured = int(result.stdout) if result.returncode == 0 else None
    if measured is not None and override not in (None, measured):
        raise ValueError('--cacheline conflicts with hw.cachelinesize')
    size = measured if measured is not None else override
    if size is None:
        raise ValueError('sysctl unavailable, pass --cacheline measured on this VM')
    if not 16 <= size <= 4096 or size & (size - 1):
        raise ValueError('expected power-of-two cache line size in bytes (16..4096)')
    return size


def stage(source, work):
    root = work / RELEASE
    if source.is_dir():
        if not (source / 'src/qemu/util/cacheinfo.c').is_file() or work.is_relative_to(source):
            raise ValueError('expected a clean unpacked PyPI source distribution')
        shutil.copytree(source, root, symlinks=True)
    else:
        archive = work / (RELEASE + '.tar.gz')
        shutil.copyfile(source, archive)
        if hashlib.sha256(archive.read_bytes()).hexdigest() != ARCHIVE_SHA256:
            raise ValueError('unexpected PyPI archive SHA-256')
        sp.run(['/usr/bin/tar', '-xzf', archive, '-C', work], check=True)

    digest = hashlib.sha256()
    for path in sorted(root.rglob('*'), key=lambda p: p.relative_to(root).as_posix()):
        if path.is_symlink() or not (path.is_dir() or path.is_file()):
            raise ValueError(f'unexpected source entry {path}')
        if path.is_file():
            digest.update(path.relative_to(root).as_posix().encode() + b'\0')
            digest.update(hashlib.sha256(path.read_bytes()).digest())
    if digest.hexdigest() != TREE_SHA256:
        raise ValueError('unexpected source tree SHA-256')
    return root


def patch(root, size):
    # QEMU queries sysctl first. In a restricted VM the subsequent MRS can trap.
    path = root / 'src/qemu/util/cacheinfo.c'
    code = path.read_text()
    for old, new in (
        ('    long size;', '    long size = 0;'),
        ('if (!sysctlbyname("hw.cachelinesize", &size, &len, NULL, 0)) {\n'
         '        *isize = *dsize = size;\n    }',
         'if (sysctlbyname("hw.cachelinesize", &size, &len, NULL, 0) ||\n'
         '        size < 16 || size > 4096 || (size & (size - 1))) {\n'
         f'        size = {size};\n'
         '    }\n    *isize = *dsize = size;'),
        ('#if defined(__aarch64__)', '#if defined(__aarch64__) && !defined(__APPLE__)'),
    ):
        if code.count(old) != 1:
            raise ValueError(f'cacheinfo.c source mismatch at {old}')
        code = code.replace(old, new)
    path.write_text(code)


SMOKE = """
from pathlib import Path
import sys
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, __version__
from unicorn.arm64_const import UC_CPU_ARM64_MAX, UC_ARM64_REG_X0
from unicorn.unicorn_py3.unicorn import uclib
assert __version__ == '2.1.4' and Path(uclib._name).samefile(sys.argv[1])
uc = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
uc.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
uc.mem_map(0x10000, 0x4000)
uc.mem_write(0x10000, bytes.fromhex('200580d2'))  # mov x0, #41
uc.emu_start(0x10000, 0x10004)
assert uc.reg_read(UC_ARM64_REG_X0) == 41
"""


def build(work, root, dest):
    env = dict(PATH=os.environ['PATH'], TMPDIR=str(work), HOME=str(work), ARCHFLAGS='-arch arm64')
    shim = '/opt/homebrew/Library/Homebrew/shims/mac/super/bin/pkg-config'
    pkg = os.environ.get('PKG_CONFIG') or shutil.which('pkg-config') or shutil.which('pkgconf') or shim
    if not shutil.which(pkg):
        raise ValueError('pkg-config or pkgconf required')
    env['PKG_CONFIG'] = pkg
    out = work / 'build'

    def run(*cmd):
        result = sp.run(cmd, cwd=work, env=env, text=True, stdout=sp.PIPE, stderr=sp.STDOUT)
        if result.returncode:
            print(result.stdout, file=sys.stderr)
            result.check_returncode()

    run('cmake', '-G', 'Ninja', '-S', root / 'src', '-B', out, '-DCMAKE_BUILD_TYPE=Release',
        '-DUNICORN_ARCH=aarch64', '-DCMAKE_OSX_ARCHITECTURES=arm64',
        '-DUNICORN_LEGACY_STATIC_ARCHIVE=OFF')
    run('cmake', '--build', out, '--target', 'unicorn', 'test_arm64', '--parallel', '6')
    run(out / 'test_arm64')
    lib = dest / 'unicorn/lib/libunicorn.2.dylib'
    shutil.copytree(root / 'unicorn', dest / 'unicorn')
    lib.parent.mkdir(exist_ok=True)
    shutil.copyfile(out / lib.name, lib)
    env.update(PYTHONPATH=str(dest), LIBUNICORN_PATH=str(lib.parent))
    run(PYTHON, '-B', '-S', '-c', SMOKE, lib)
    print('PASS Unicorn ARM64 unit tests, Python dylib selection, mem_map and execution', file=sys.stderr)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path, help='local unicorn-2.1.4.tar.gz or clean unpacked PyPI tree')
    parser.add_argument('--cacheline', type=int, help='local hw.cachelinesize in bytes if sysctl is restricted')
    args = parser.parse_args()
    if sys.platform != 'darwin' or platform.machine() != 'arm64':
        parser.error('native arm64 macOS required')
    os.umask(0o077)
    size = cacheline(args.cacheline)
    tmp = Path(tempfile.mkdtemp(prefix='y700-usb-unicorn-', dir='/private/tmp'))
    dest = tmp / 'host-deps'
    try:
        with tempfile.TemporaryDirectory(dir=tmp) as folder:
            work = Path(folder)
            root = stage(args.source.resolve(strict=True), work)
            patch(root, size)
            build(work, root, dest)
    except BaseException:
        shutil.rmtree(tmp)
        raise
    print(dest)


if __name__ == '__main__':
    try:
        main()
    except (ValueError, OSError, sp.CalledProcessError) as exc:
        raise SystemExit(str(exc))
