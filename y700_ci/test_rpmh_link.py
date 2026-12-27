# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Joint FC camera and TM03 video consumers with the existing GPU active-writes path."""
from pathlib import Path
import subprocess as sp
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path[:0] = [str(ROOT), str(ROOT/'y700_turnipmetal')]
from y700_camera import stage
import lab
import tm03


def run(out):
    lab.require_upstream()
    stage.stage(out/'camera')
    camera = out/'camera/src/drivers/soc/camera'
    common = ROOT/'y700-macos/drivers/common'
    video = tm03.stage_video(out/'tm03')
    gpu, = (common.parent/'soc/gpu'/lab.GPU).glob('*/platform/sm8750/Sm8750Rpmh.c')
    flags = ['-Wall', '-Wextra', '-Werror', '-O1', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
             '-I', out/'tm03', '-I', camera, '-I', video, '-I', common/'include', '-I', common/'rpmh', '-I', gpu.parent]

    def command(*args):
        sp.run(args, cwd=out, check=True)

    for first in ('CAMERA_FIRST', 'VIDEO_FIRST'):
        command('clang++', '-std=c++20', *flags, '-DKERNEL', '-D'+first, '-c',
                HERE/'test_rpmh_link.cpp', '-o', first+'.o')
    command('clang', '-std=c11', *flags, '-DADRENO830_MACOS', '-c', gpu, '-o', 'gpu.o')
    command('clang', '-std=c11', *flags, '-c', HERE/'test_rpmh_link.c', '-o', 'receiver.o')
    for first in ('CAMERA_FIRST', 'VIDEO_FIRST'):
        command('clang++', '-std=c++20', *flags, first+'.o', 'gpu.o', 'receiver.o', '-o', first)
        command(out/first)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as folder:
        run(Path(folder).resolve())
