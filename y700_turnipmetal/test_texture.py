# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Run the public getters from the staged Objective-C++ implementation."""
from pathlib import Path
import hashlib
import os
import shutil
import subprocess as sp
import sys
import tempfile
from unittest.mock import patch
import lab
import texture_driver as driver

SOURCE = lab.UP/'userland/metal/driver/Texture.mm'


def exercise(source, w):
    start = source.index('- (MTLTextureUsage)usage {')
    ending = source.index('- (MTLTextureSwizzleChannels)swizzle', start)
    fb, = [row for row in source.splitlines() if row.startswith('- (BOOL)isFramebufferOnly')]
    (w/'PublicUsage.inc').write_text(source[start:ending]+fb+'\n')
    sp.run(['/usr/bin/clang++','-std=c++20','-O1','-Wall','-Wextra','-Werror','-fobjc-arc',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-framework','Foundation','-I',w,lab.HERE/'test_texture.mm','-o',w/'test'], check=True)
    sp.run([w/'test'], check=True, timeout=30)


def rejects(action, reason=ValueError):
    try:
        action()
    except reason:
        return
    raise AssertionError('invalid texture driver input accepted')


def source_tests(root):
    with patch.dict(os.environ, GIT_ALLOW_PROTOCOL='', GIT_NO_LAZY_FETCH='1', GIT_NO_REPLACE_OBJECTS='1'):
        staged = driver.sources(root)
    raw = SOURCE.read_text()
    assert raw == (staged/'userland/metal/driver/Texture.mm').read_text()
    adapted = driver.adapt(raw)
    assert adapted.count(driver.NEW)==1 and adapted.replace(driver.NEW, driver.OLD)==raw
    assert 'descriptor.usage = _shape.usage;' in adapted
    assert 'may(usage, MTLTextureUsageShaderWrite)' in adapted
    for stale in (adapted, raw.replace(driver.OLD,''), raw+driver.OLD,
                  raw.replace('_shape.usage == MTLTextureUsageRenderTarget', 'true')):
        rejects(lambda: driver.adapt(stale))
    exercise(adapted,root)
    header = staged/'drivers/common/include/SurfacePixels.h'
    header.write_bytes(header.read_bytes()+b'\n')
    assert driver.tree(staged)!=driver.INPUTS
    (staged/'duplicate.h').symlink_to(header)
    rejects(lambda: driver.tree(staged))


def publication(root):
    stale = root/'existing'
    stale.write_bytes(b'initial')
    link = root/'dangling'
    link.symlink_to(root/'missing')
    store = root/'store'
    sp.run(['git','init','--quiet','--bare',store],check=True)
    for dest in (stale, root, link, lab.ROOT/'cached-metal', Path('relative')):
        rejects(lambda: driver.build(store,dest))
    inside = store/'nested'
    inside.mkdir()
    with patch.object(driver, 'tools', side_effect=AssertionError('accepted read-only destination')):
        for base in (lab.ROOT, lab.UP, lab.INPUT, store, inside):
            rejects(lambda: driver.build(store,base.resolve()/'new-driver'))
            other = base.resolve().with_name(base.resolve().name.swapcase())
            if other.exists() and other.samefile(base):
                rejects(lambda: driver.build(store,other/'new-driver'))
        alias = store.with_name('STORE')
        if alias.exists() and alias.samefile(store):
            rejects(lambda: driver.build(store,alias/'nested/new-driver'))
    candidate = root/'new'
    source = root/'input'
    source.write_bytes(b'unexpected')
    rejects(lambda: driver.publish(source,candidate))
    assert not candidate.exists()
    def fail_copy(src,dest):
        dest.write_bytes(src.read_bytes()[:3])
        raise OSError('interrupted copy')
    before = set(root.iterdir())
    with patch.object(driver.shutil, 'copyfile', fail_copy):
        rejects(lambda: driver.publish(source,candidate), OSError)
    assert before==set(root.iterdir()) and not candidate.exists()
    with patch.object(driver, 'DRIVER', hashlib.sha256(b'expected').hexdigest()):
        source.write_bytes(b'expected')
        rejects(lambda: driver.publish(source,stale), FileExistsError)
        rejects(lambda: driver.publish(source,link), FileExistsError)
        driver.publish(source,candidate)
        source.write_bytes(b'changed')
        assert candidate.read_bytes()==b'expected' and candidate.stat().st_nlink==1
    assert stale.read_bytes()==b'initial' and link.is_symlink() and not link.exists()
    print('PASS source and header drift, redirected and occupied destinations, failed copy and fresh publication')


def git_roots(root):
    work = root/'checkout'
    bare = root/'mirror.git'
    other = root/'separate'
    extra = root/'metadata'
    sp.run(['git','init','-q',work],check=True)
    sp.run(['git','init','-q','--bare',bare],check=True)
    sp.run(['git','init','-q','--separate-git-dir',extra,other],check=True)
    for source, meta in ((work,work/'.git'), (bare,bare), (other,extra)):
        for name in ('objects','refs'):
            rejects(lambda: driver.destination(meta/name,source/'driver'))
            rejects(lambda: driver.destination(source,meta/name/'driver'))
        rejects(lambda: driver.destination(source,source/'driver'))
        assert os.path.samestat(driver.destination(source,root/'sibling'),root.stat())
    rejects(lambda: driver.destination(work/'.git',root/'sibling'))
    child = work/'child'
    child.mkdir()
    rejects(lambda: driver.destination(child,root/'sibling'))
    print('PASS worktree, bare and separate Git roots, metadata subdirectories and external sibling')


def selection(root):
    other = root/'other'
    other.mkdir()
    for name in ('ninja','glslangValidator','bison','zstd','python3.16','c++','meson'):
        (other/name).symlink_to('/usr/bin/false')
    with patch.dict(os.environ, PATH=str(other)+':'+os.environ['PATH'], CXX_FOR_BUILD='wrong'):
        driver.tools(root)
        assert os.environ['CXX_FOR_BUILD']=='/usr/bin/clang++'
        assert shutil.which('c++')=='/usr/bin/c++' and not shutil.which('python3.16')
        interpreter, prefix = lab.output('python3','-c','import sys; print(sys.executable); print(sys.prefix)').splitlines()
        assert os.path.samefile(interpreter,sys.executable) and os.path.samefile(prefix,sys.prefix)
    print('PASS build interpreter and system C++ isolation')


def replacement(root):
    output = root/'destination'
    output.mkdir()
    store = root/'isolated.git'
    sp.run(['git','init','--quiet','--bare',store],check=True)
    def swap(*_):
        output.rename(root/'previous')
        output.mkdir()
    with patch.object(driver,'environment'), patch.object(driver,'tools'), \
            patch.object(driver,'original'), patch.object(driver,'sources'), \
            patch.object(driver,'backend',return_value=(None,None)), patch.object(driver,'frontend'), \
            patch.object(driver,'verify',side_effect=swap), patch.object(driver,'publish') as publish:
        rejects(lambda: driver.build(store,output/'driver'))
        publish.assert_not_called()
    assert (root/'previous').is_dir() and not list(output.iterdir())
    print('PASS replacement of the output directory during a build is rejected')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as t:
        root = Path(t).resolve()
        source_tests(root)
        publication(root)
        git_roots(root)
        selection(root)
        replacement(root)
