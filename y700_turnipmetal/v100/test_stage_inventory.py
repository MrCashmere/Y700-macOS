# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import hashlib
import os
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from stage_inventory import inventory,seal,verify

class SourceExport(unittest.TestCase):
    def test_membership(self):
        with TemporaryDirectory() as temp:
            d=Path(temp); a=d/'Bandwidth.inc'; a.write_text('source'); (d/'candidate.json').write_text('{}')
            h,n=seal(d); self.assertEqual((verify(d,h),n),(2,2))
            a.write_text('changed'); self.assertRaises(ValueError,verify,d,h)
            a.write_text('source'); a.rename(d/'renamed'); self.assertRaises(ValueError,verify,d,h)
            (d/'renamed').rename(a); os.chmod(a,0o700); self.assertRaises(ValueError,verify,d,h)
            os.chmod(a,0o600); a.unlink(); self.assertRaises(ValueError,verify,d,h)
            a.write_text('source'); extra=d/'new';extra.mkdir(); self.assertRaises(ValueError,verify,d,h)
            extra.rmdir(); self.assertEqual(verify(d,h),2)
            a.write_text('changed'); (d/'source-inventory.json').write_bytes(inventory(d)[0])
            self.assertRaises(ValueError,verify,d,h)
    def test_links(self):
        with TemporaryDirectory() as temp:
            d=Path(temp);(d/'a').write_text('x');(d/'b').write_text('x');l=d/'link';l.symlink_to('a')
            h,n=seal(d); self.assertEqual((verify(d,h),n),(2,2))
            l.unlink();l.symlink_to('b');self.assertRaises(ValueError,verify,d,h)
            l.unlink();l.symlink_to('../outside');self.assertRaises(ValueError,verify,d,h)

if __name__=='__main__': unittest.main()
