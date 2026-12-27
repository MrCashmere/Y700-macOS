# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Host build helpers on text and in-memory fixtures. No installer entry point is invoked."""
import ast
from hashlib import sha256
from pathlib import Path
import runpy
import shutil
import tempfile
import unittest
from unittest.mock import patch

REPO = Path(__file__).resolve().parents[1]/'y700-macos'


class FileIdentity(unittest.TestCase):
    def test_same_file_and_aliases(self):
        script = REPO/'tools/installer-pack'
        module = runpy.run_path(str(script))
        outer, = [n for n in ast.parse(script.read_text()).body if isinstance(n, ast.FunctionDef) and n.name == 'main']
        add, = [n for n in outer.body if isinstance(n, ast.FunctionDef) and n.name == 'add']
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder).resolve()
            directory = root/'out'
            directory.mkdir()
            alias = root/'alias'
            alias.symlink_to(directory, target_is_directory=True)
            target = directory/'input.txt'
            source = root/'source.txt'
            source.write_bytes(b'source')
            files = {}
            module.update(out=alias.resolve(), names={'sample': target.name}, files=files)
            exec(compile(ast.Module([add], []), str(script), 'exec'), module)
            hardlink = root/'hardlink'
            with patch.object(shutil, 'copyfile', wraps=shutil.copyfile) as copy:
                for path, expected in ((source, 1), (target, 0), (alias/target.name, 0), (hardlink, 0), (source, 1)):
                    with self.subTest(path=str(path), copies=expected):
                        if path == hardlink:
                            hardlink.hardlink_to(target)
                        if path == source and target.exists():
                            source.write_bytes(b'other source')
                        copy.reset_mock()
                        files.clear()
                        module['add']('sample', path)
                        self.assertEqual(copy.call_count, expected)
                        self.assertEqual(target.read_bytes(), path.read_bytes())
                        self.assertEqual(files, {'sample': dict(name='input.txt', bytes=target.stat().st_size,
                                                                sha256=sha256(target.read_bytes()).hexdigest())})
                with self.assertRaises(FileNotFoundError):
                    module['add']('sample', root/'missing')
                link = directory/'indirect'
                link.symlink_to(source)
                (root/'indirect').write_bytes(b'candidate')
                with self.assertRaises(ValueError):
                    module['add']('indirect', root/'indirect')
                self.assertEqual(source.read_bytes(), b'other source')


if __name__ == '__main__':
    unittest.main()
