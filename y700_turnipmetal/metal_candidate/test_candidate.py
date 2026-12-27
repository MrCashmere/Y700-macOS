#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Public, dependency-light checks. The actual arm64e and Vulkan suites run in reproduce.py."""
from pathlib import Path
import tempfile
import subprocess as sp
import unittest
from unittest.mock import patch

import frontend
import stage


class Candidate(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.work = Path(tmp.name).resolve()
        cls.src = stage.prepare(cls.work)

    def test_render_stage_keys(self):
        frontend.check(self.src, self.work, 'StageKeys')

    def test_depth_and_stencil(self):
        frontend.check(self.src, self.work, 'Depth')

    def test_argument_layout(self):
        frontend.check(self.src, self.work, 'Arguments')

    def test_dispatch_dimensions(self):
        frontend.check(self.src, self.work, 'Dispatch')

    def test_shared_texture_properties(self):
        frontend.check(self.src, self.work, 'Shared')

    def test_heap_slots(self):
        frontend.check(self.src, self.work, 'TextureSlots')

    def test_pipeline_and_barriers(self):
        for file in (self.src/'tests/metal/hazards.cpp', self.src/'tests/metal/pipeline_variants.cpp', stage.HERE/'Variants.cpp'):
            with self.subTest(file=file):
                exe = self.work/file.stem
                sp.run(['/usr/bin/clang++', '-std=c++20', '-O1', '-Wall', '-Wextra', '-Werror', '-pthread',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', self.src/'userland/metal/driver',
                        file, '-o', exe], check=True)
                sp.run([exe], check=True, timeout=30)

    def test_no_mixed_objects(self):
        # Exercise the production comparison logic on miniature disjoint binaries.
        spec = stage.manifest()
        folder = self.work/'prepared'
        folder.mkdir()
        marker = folder/'tu_shader.cc'
        marker.write_bytes(b'candidate backend')
        spec['prepared'] = stage.release.tree(folder)
        compiler, driver, header = (self.work/name for name in ('compiler', 'driver', 'shaders'))
        for path in (compiler, driver, header):
            path.write_bytes(('new ' + path.name).encode())
            spec[path.name] = stage.lab.digest(path)
        spec['identity'] = stage.release.load(self.src, 'metal_driver').compiler_identity(compiler).hex()

        def verify():
            return stage.check_pair(self.src, folder, header, compiler, driver)

        with patch.object(stage, 'manifest', return_value=spec):
            key = verify()
            for file in (marker, header, compiler, driver, self.src/'userland/metal/shader_abi.h',
                         self.src/'userland/metal/mesa/series', self.src/'userland/metal/compiler/memory.cpp',
                         self.src/f'drivers/soc/gpu/{stage.lab.GPU}/gpu_abi.h'):
                with self.subTest(file=file.name):
                    original = file.read_bytes()
                    try:
                        file.write_bytes(original + b'old')
                        with self.assertRaises(ValueError):
                            verify()
                    finally:
                        file.write_bytes(original)
            with patch.dict(spec, identity=stage.lab.COMPILER):
                with self.assertRaises(ValueError):
                    verify()
            compiler.write_bytes(b'another independent build')
            spec['compiler'] = stage.lab.digest(compiler)
            with self.assertRaises(ValueError):
                verify()
            spec['identity'] = stage.release.load(self.src, 'metal_driver').compiler_identity(compiler).hex()
            self.assertNotEqual(key, verify())

    def test_patch_provenance(self):
        spec = stage.manifest()
        names = [row['file'] for row in spec['steps']]
        self.assertEqual(len(names), len(set(names)))
        self.assertEqual(set(names), {f.name for f in stage.HERE.rglob('*.patch')})
        series = (self.src/'userland/metal/mesa/series').read_text().splitlines()
        self.assertEqual(series[21:], [s['file'] for s in spec['steps'] if s.get('mesa')])
        for row in spec['steps']:
            if row.get('mesa'):
                path = stage.HERE/'mesa'/row['file']
                corrupt = self.work/path.name
                corrupt.write_bytes(path.read_bytes() + b'drift')
                with self.assertRaises(ValueError):
                    stage.mesa_patch(corrupt, row['sha256'])


if __name__ == '__main__':
    unittest.main()
