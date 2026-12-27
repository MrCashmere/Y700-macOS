# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Exercise the container's audio recipe on the host up to the XNU compiler."""
from functools import partial
from hashlib import sha256
import json
import os
from pathlib import Path, PosixPath
from runpy import run_path
import shutil
import struct
import subprocess
import sys
import tempfile
import tomllib
import unittest
from unittest.mock import Mock, patch

REPO = Path(__file__).resolve().parents[4]
BOARD = (REPO / 'boards/erhai/board.toml').read_text()


class AudioCompile(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.repo = self.root / 'project'
        self.build = self.root / 'build'
        self.build.mkdir()
        self.work = self.build / 'audio'
        self.soc = self.repo / 'drivers/soc'
        self.board = self.repo / 'boards/erhai/board.toml'
        self.board.parent.mkdir(parents=True)
        self.board.write_text(BOARD)
        (self.repo / 'pins').mkdir()
        shutil.copyfile(REPO / 'pins/kernel-build.lock.toml', self.repo / 'pins/kernel-build.lock.toml')
        for name in ('audio', 'audio-input'):
            shutil.copytree(REPO / 'drivers/soc' / name, self.soc / name)
        for name in ('tools', 'drivers/common', 'drivers/soc/adsp', 'drivers/soc/power',
                     'drivers/soc/wifi', 'drivers/soc/gpu', 'drivers/soc/frametrace'):
            (self.repo / name).symlink_to(REPO / name, target_is_directory=True)
        self.objects = Mock()

    def compile(self, *targets):
        def mounted(name):
            path = PosixPath(name)
            return self.root / path.relative_to('/') if path.parts[:2] in (('/', 'project'), ('/', 'build')) else path

        def drivers(path):
            module = run_path(path)
            module['compile_driver'].__globals__['_compile_objects'] = self.objects
            return module

        script = str(self.soc / 'audio/compile.py')
        with patch('pathlib.Path', wraps=PosixPath, side_effect=mounted), patch('runpy.run_path', drivers), \
                patch.dict(os.environ, MACOS_SDK=str(self.root / 'no-sdk')), patch.object(sys, 'argv', [script, *targets]):
            run_path(script)

    def test_service_without_audio(self):
        self.board.write_text(BOARD.replace('[audio]', '[unused]').replace('[audio.capture]', '[unused.capture]'))
        self.compile('ErhaiAdsp')
        self.assertEqual(list(self.work.iterdir()), [self.work / 'ErhaiAdspBoard.h'])
        self.objects.assert_called_once()
        name, sources, target = self.objects.call_args.args
        self.assertEqual(name, 'ErhaiAdsp')
        self.assertEqual(target, self.build / 'native-kexts/ErhaiAdsp')
        self.assertEqual(json.loads(target.with_suffix('.json').read_text())['objects'], str(target / 'objects.json'))
        source, = [p for p in sources if p.name == 'Sm8750Adsp.cpp']
        lines = [line for line in source.read_text().splitlines()
                 if line.startswith('#include "Erhai') or 'ERHAI_ADSP_' in line]
        for key, value in tomllib.loads(BOARD)['adsp'].items():
            macro = 'ERHAI_ADSP_' + key.upper()
            lines.append(f'static_assert({macro} == {value}ULL && std::is_same_v<decltype({macro}), unsigned long long>);')
        flags = ['-I' + str(p) for p in self.objects.call_args.kwargs['includes']]
        subprocess.run(['c++', '-std=c++17', '-Werror', '-fsyntax-only', *flags, '-x', 'c++', '-'],
                       input='#include <stdint.h>\n#include <type_traits>\n' + '\n'.join(lines), text=True, check=True)

    def test_missing_adsp(self):
        self.board.write_text(BOARD.replace('[adsp]', '[unused]'))
        with self.assertRaisesRegex(KeyError, 'adsp'):
            self.compile('ErhaiAdsp')
        self.objects.assert_not_called()

    def profile(self):
        # One synthetic register per channel in the ACF v1 layout read by aw-profile.py.
        start = 68 + 8 * 64
        data = bytearray(start + 8 * 68)
        struct.pack_into('<I', data, 0, 0x0a15f908)
        struct.pack_into('<4I', data, 52, 8 * 64, 8, 68, 1)
        for channel in range(8):
            offset = start + channel * 68
            struct.pack_into('<4H4I', data, 68 + channel * 64 + 20, channel, 0, 0, 0, 4, 68, offset, 0)
            struct.pack_into('<IHH', data, offset + 60, 1, 0, channel)
        acf = self.repo / 'firmware/vendor/erhai/audio/aw88261_acf.bin'
        acf.parent.mkdir(parents=True)
        acf.write_bytes(data)
        (self.repo / 'pins/audio.lock.toml').write_text(
            f'[[file]]\nname = "{acf.name}"\nsha256 = "{sha256(data).hexdigest()}"\n')
        return acf

    def test_default_and_audio(self):
        self.profile()
        self.compile()
        self.assertEqual([call.args[0] for call in self.objects.call_args_list], ['ErhaiAdsp', 'ErhaiAudio'])
        headers = {p.name: p.read_bytes() for p in self.work.iterdir()}
        self.assertEqual(set(headers), {'ErhaiAdspBoard.h', 'ErhaiAudioBoard.h', 'ErhaiMicBoard.h', 'AwProfile.h'})
        self.assertNotIn(b'ERHAI_ADSP_', headers['ErhaiAudioBoard.h'])
        del headers['ErhaiAdspBoard.h']
        shutil.rmtree(self.work)
        self.objects.reset_mock()
        self.board.write_text(BOARD.replace('[adsp]', '[unused]'))
        self.compile('ErhaiAudio')
        self.assertEqual([call.args[0] for call in self.objects.call_args_list], ['ErhaiAudio'])
        self.assertEqual({p.name: p.read_bytes() for p in self.work.iterdir()}, headers)

    def test_audio_still_requires_capture_and_valid_profile(self):
        self.profile().write_bytes(b'invalid')
        capture = partial(subprocess.run, stderr=subprocess.PIPE, text=True)
        self.board.write_text(BOARD.replace('[audio.capture]', '[unused]'))
        with patch('subprocess.run', capture), self.assertRaises(subprocess.CalledProcessError) as error:
            self.compile()
        self.assertEqual(error.exception.cmd[1], self.soc / 'audio-input/board-header.py')
        self.assertIn("KeyError: 'capture'", error.exception.stderr)
        self.objects.assert_not_called()
        self.board.write_text(BOARD)
        with patch('subprocess.run', capture), self.assertRaises(subprocess.CalledProcessError) as error:
            self.compile('ErhaiAudio')
        self.assertEqual(error.exception.cmd[1], self.soc / 'audio/aw-profile.py')
        self.assertIn('unexpected ACF digest', error.exception.stderr)
        self.objects.assert_not_called()


if __name__ == '__main__':
    unittest.main()
