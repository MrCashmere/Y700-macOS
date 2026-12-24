# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Offline identity checks, without a firmware image or connected device."""
import plistlib
import struct
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch
import y700_release as release
import usb_accessories as usb


def main():
    rows = [dict(CFBundleIdentifier=n, _PrelinkExecutableLoadAddr=1, OSBundleLibraries={usb.CLOCK: '1'})
            for n in sorted(usb.REQUIRED)]
    usb.check(rows)
    for row in rows:
        for field, value in [('_PrelinkExecutableLoadAddr', 0), ('OSBundleLibraries', {})]:
            if field == 'OSBundleLibraries' and row['CFBundleIdentifier'] != usb.AUDIO:
                continue
            with patch.dict(row, {field: value}):
                try:
                    usb.check(rows)
                except ValueError:
                    continue
                raise AssertionError(f"Accepted invalid {field} for {row['CFBundleIdentifier']}")
    assert release.VERSION == '0.14.9' and release.SERIES == 'I'
    assert (release.ROOT/'y700-macos/VERSION').read_text().strip() == '0.14.0'
    commit = '123456789abc'
    record = release.FIRMWARE_KEY + struct.pack('<I', len(release.BASE)) + release.BASE
    loader = b'firmware-version'.ljust(32, b'\0') + struct.pack('<I', 4) + b'abc\0'
    updated = release.stamp_tree(record + loader, commit)
    assert updated[36:80] == b'Y700-macOS TB322FC I v0.14.9 (123456789abc)\0'
    assert updated[:36] == record[:36] and updated[80:] == loader
    for bad in (b'', record + record, record[:-1], updated, record.replace(b'0.14.0', b'0.14.1')):
        try:
            release.stamp_tree(bad, commit)
        except ValueError:
            continue
        raise AssertionError('Unexpected boot property accepted')
    with TemporaryDirectory() as tmp, patch.object(release, 'revision', return_value=commit):
        out = Path(tmp)
        info = out/'ErhaiStatus.app/Contents/Info.plist'
        info.parent.mkdir(parents=True)
        info.write_bytes(plistlib.dumps(dict(CFBundleIdentifier='org.erhai.status',
                                            NSHumanReadableCopyright='Upstream')))
        for _ in range(2):
            release.stage(out)
            meta = plistlib.loads(info.read_bytes())
            assert meta['CFBundleVersion'] == meta['CFBundleShortVersionString'] == release.VERSION
            assert meta['Y700Release'] == 'I' and release.read_version(out/'VERSION') == commit
            assert meta['NSHumanReadableCopyright'].endswith('Upstream')
            assert meta['NSHumanReadableCopyright'].count('MrCashmere ·') == 1
            assert release.LICENSE.read_bytes() in (out/'NOTICE').read_bytes()
    print('PASS Y700 I v0.14.9, bounded firmware identity, app metadata and upstream notices')


if __name__ == '__main__':
    main()
