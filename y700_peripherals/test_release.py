# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Offline identity checks, without a firmware image or connected device."""
import plistlib
import struct
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch
import y700_release as release
import usb_accessories as usb


def touch_dependency(apple):
    prefix = 'org.erhai.driver.'
    names = [prefix+n for n in ('ErhaiTouch', 'ARMPlatformStandIn')] + [prefix+str(i) for i in range(28)]
    version = release.VERSION
    rows = [dict(CFBundleIdentifier=n, CFBundleVersion=version, CFBundleShortVersionString=version,
                 OSBundleLibraries={}) for n in names]
    for i in range(47):
        rows[i % 30]['OSBundleLibraries'][names[(i+2+i//30) % 30]] = version

    def packed():
        return plistlib.dumps({'_PrelinkInfoDictionary': apple+rows})

    base = packed()
    old = base.replace(version.encode(), release.PREVIOUS.encode())
    release.check_collection(old, version=release.PREVIOUS)
    release.check_collection(base)
    rows[0]['OSBundleLibraries'][names[1]] = version
    release.check_collection(packed(), touch_dma_base=base)
    # A count alone would also accept a different provider or a change
    # to an unrelated existing edge.
    release.check_collection(packed(), touch_dma_base=old, base_version=release.PREVIOUS)
    invalid = [(packed(), None), (base, base), (old, None), (packed(), old),
               (packed().replace(version.encode(), release.PREVIOUS.encode(), 1), base)]
    # A second entry with the same ID and no libraries leaves the set of
    # names and the dependency count unchanged. Check both inputs.
    duplicate = dict(rows[0], OSBundleLibraries={})
    def duplicate_entry(image):
        doc = plistlib.loads(image)
        doc['_PrelinkInfoDictionary'].append(duplicate)
        return plistlib.dumps(doc)
    invalid.extend([(duplicate_entry(base), None), (duplicate_entry(packed()), base),
                    (packed(), duplicate_entry(base))])
    for i in (0, 1):
        with patch.dict(rows[i]['OSBundleLibraries']):
            del rows[i]['OSBundleLibraries'][names[1 if i == 0 else 3]]
            rows[i]['OSBundleLibraries'][names[9]] = version
            invalid.append((packed(), base))
    for data, reference in invalid:
        try:
            release.check_collection(data, touch_dma_base=reference)
        except AssertionError:
            continue
        raise AssertionError('accepted unexpected Touch DMA dependencies')


def main():
    rows = [dict(CFBundleIdentifier=n, _PrelinkExecutableLoadAddr=1, OSBundleLibraries={usb.CLOCK: '1'})
            for n in sorted(usb.REQUIRED)]
    usb.check(rows)
    for row in rows:
        # A duplicate with an empty load address can disappear when the
        # next row has the same bundle identifier and a usable address.
        duplicate = dict(row, _PrelinkExecutableLoadAddr=0)
        for image in ([duplicate, *rows], [*rows, duplicate], [*rows, row]):
            try:
                usb.check(image)
            except ValueError:
                continue
            raise AssertionError(f"Accepted duplicate USB executable {row['CFBundleIdentifier']}")
        for field, value in [('_PrelinkExecutableLoadAddr', 0), ('OSBundleLibraries', {})]:
            if field == 'OSBundleLibraries' and row['CFBundleIdentifier'] != usb.AUDIO:
                continue
            with patch.dict(row, {field: value}):
                try:
                    usb.check(rows)
                except ValueError:
                    continue
                raise AssertionError(f"Accepted invalid {field} for {row['CFBundleIdentifier']}")
    no_clock = [dict(row) for row in rows]
    next(row for row in no_clock if row['CFBundleIdentifier'] == usb.AUDIO).pop('OSBundleLibraries')
    try:
        usb.check(no_clock)
    except ValueError:
        pass
    else:
        raise AssertionError("Accepted USB audio with no library list")
    touch_dependency(rows)
    assert release.VERSION == '0.15.0' and release.SERIES == 'I'
    assert (release.ROOT/'y700-macos/VERSION').read_text().strip() == '0.14.0'
    commit = '123456789abc'
    record = release.FIRMWARE_KEY + struct.pack('<I', len(release.BASE)) + release.BASE
    loader = b'firmware-version'.ljust(32, b'\0') + struct.pack('<I', 4) + b'abc\0'
    updated = release.stamp_tree(record + loader, commit)
    assert updated[36:80] == b'Y700-macOS TB322FC I v0.15.0 (123456789abc)\0'
    old = record.replace(release.BASE, release.previous_firmware())
    assert release.stamp_tree(old + loader, commit, source=release.previous_firmware()) == updated
    assert updated[:36] == record[:36] and updated[80:] == loader
    for bad in (b'', old, record + record, record[:-1], updated, record.replace(b'0.14.0', b'0.14.1')):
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
    print('PASS Y700 I v0.15.0, bounded firmware identity, app metadata and upstream notices')


if __name__ == '__main__':
    main()
