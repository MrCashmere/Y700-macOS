# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Export only a matched public userspace graphics source cohort; no builds or device access."""
import hashlib
import io
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tarfile

BASE='1742d13b3c60e24b8de0e1f117b74b914a2fe15b'
ASYNC='ade33df5b56ad145a64df4a7e13c2f2c9304c161'
TEN='5a74bacf245355744dcac9abbd8e92332e4bd87e'
REL='39d81f482b9b9487c342f113470ca6cd59a47a90'
HERE=Path(__file__).resolve().parent
V100=HERE.parents[1]/'v100'
ASYNC_PATHS={'driver/CommandBuffer.h','driver/CommandBuffer.mm','driver/Queue.mm','tests/conformance/cases/CommandBuffers.mm'}
TEN_PATHS={'SurfacePixels.h','docs/ARCHITECTURE.en.md','docs/ARCHITECTURE.md','driver/Draws.h','driver/Draws.mm',
    'driver/Pipeline.h','driver/Pipeline.mm','driver/RenderPass.h','driver/RenderPass.mm','driver/Texture+Bytes.mm',
    'driver/Texture.h','driver/Texture.mm','driver/Transfers.mm','tests/backend/backend_test.cpp','tests/conformance/cases/Surfaces.mm'}
PATHS=('driver','backend/heap.cc','SurfacePixels.h','gpu_abi.h','shader_abi.h','nir_commands.h','tests/host-tests.toml',
       'tests/conformance/cases','tests/backend/backend_test.cpp','LICENSE','LICENSES','NOTICE')
def git(repo,*args):return sp.check_output(['git','--no-replace-objects','-C',repo,*args])
def diff(repo,a,b):return set(git(repo,'diff','--name-only',a,b).decode().splitlines())
def prepare(repo,root):
    for commit,parent in ((REL,TEN),(TEN,ASYNC),(ASYNC,BASE)):
        if git(repo,'rev-parse',commit+'^').decode().strip()!=parent:raise ValueError('source history is not the reviewed tag sequence')
    if (diff(repo,ASYNC,TEN)!=TEN_PATHS or diff(repo,BASE,ASYNC)!=ASYNC_PATHS or
        diff(repo,TEN,REL)!={'CHANGELOG.en.md','CHANGELOG.md','VERSION'}):raise ValueError('unexpected reverted cohort')
    # BASE is exactly the release's complete source tree BEFORE both unpaired
    # changes, including their tests, headers and callers; not a hand-edit to a
    # VkFormat or DX bit. Only the needed userspace component is exported here.
    data=git(repo,'archive',BASE,'--',*PATHS)
    with tarfile.open(fileobj=io.BytesIO(data)) as tar:
        if any(not (i.isfile() or i.isdir()) for i in tar): raise ValueError('non-regular archive entry')
        tar.extractall(root,filter='data')
    sp.run(['git','apply','--no-index','--whitespace=error',V100/'memoryless.patch'],cwd=root,check=True)
    # FC-only R77: default Clock::now() is sampled before give's mutex.
    # In reverse publication order, next trim must use the oldest timestamp.
    pool=root/'driver/MemorylessPool.h'
    if hashlib.sha256(pool.read_bytes()).hexdigest()!='9927ee0d7d4a05527afc1d7bd4e36ff1e9e41bdcb24d2a58bb49e892fecae9c6':
        raise ValueError('unreviewed FC memoryless pool preimage')
    sp.run(['git','apply','--no-index','--whitespace=error',HERE.parent/'audit100/storage_memoryless.patch'],cwd=root,check=True)
    if hashlib.sha256(pool.read_bytes()).hexdigest()!='0271f8da3a6a3303eec636428d611460f81be3dd480f8a942786734c9a1ff151':
        raise ValueError('unexpected FC memoryless oldest-expiry result')
    # R150: SamplerState equality compares its three float fields numerically.
    # Canonicalize signed zero in the hash copy only, not in the sampler itself.
    heap=root/'backend/heap.cc'
    if hashlib.sha256(heap.read_bytes()).hexdigest()!='95b63ed6981dce00f4df8675dd629fa97128cd5d5fdc4c3da5f1386224a0308c':
        raise ValueError('unreviewed FC sampler key hash preimage')
    sp.run(['git','apply','--no-index','--whitespace=error',HERE.parent/'audit210/gpu/sampler-zero.patch'],cwd=root,check=True)
    if hashlib.sha256(heap.read_bytes()).hexdigest()!='4639ee6cc096212696bdd4e3fa2b13cc3dd0b6fff41e4dfd1395e2134aa0346d':
        raise ValueError('unexpected FC sampler key hash postimage')
    sys.path.insert(0,str(V100))
    try:
        import metal4
        local=[str(p.relative_to(root)) for p in metal4.stage(root)]
    finally:sys.path.remove(str(V100))
    shutil.copy2(V100.parents[1]/'LICENSE',root/'LICENSE-FC')
    shutil.copy2(V100.parents[1]/'NOTICE',root/'NOTICE-FC')
    # The target renderer is deliberately NOT relabelled as a complete 1.1.0
    # or coupled to any separate compiler stage without target link validation.
    return {'userspace_cohort':BASE,'not_enabled':[ASYNC,TEN],'fc_metal4_files':local,
            'memoryless_policy_sha256':hashlib.sha256((root/'driver/MemorylessPool.h').read_bytes()).hexdigest()}
