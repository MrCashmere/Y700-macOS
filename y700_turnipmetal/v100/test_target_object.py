# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Compile harmless distinct-platform objects, no SDK or Apple source required."""
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
import unittest
from target_object import inspect_target

class ObjectTarget(unittest.TestCase):
    def test_compiler_outputs(self):
        with TemporaryDirectory() as folder:
            d=Path(folder);src=d/'leaf.c';src.write_text('int leaf(void){return 42;}\n')
            for target,wanted in [('arm64e-apple-macos26.0',True),('arm64e-apple-macos15.0',False),
                                  ('arm64e-apple-ios18.0',False),('arm64-apple-macos26.0',False)]:
                with self.subTest(triple=target):
                    out=d/(target+'.o')
                    subprocess.run([os.environ.get('CLANG','clang'),'-target',target,'-isysroot',str(d),'-ffreestanding','-c',src,'-o',out],check=True)
                    if wanted:
                        self.assertEqual(inspect_target(out),{'arch':'arm64e','kind':'MH_OBJECT','platform':'macos','minos':'26.0.0','sdk':None})
                    else:self.assertRaises(ValueError,inspect_target,out)
            self.assertRaises(ValueError,inspect_target,src)

if __name__=='__main__':unittest.main()
