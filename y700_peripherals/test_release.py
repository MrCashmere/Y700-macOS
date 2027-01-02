# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Offline identity checks, without a firmware image or connected device."""
from contextlib import redirect_stdout
from io import StringIO
from itertools import product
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
    release_matrix(base)
    old = base.replace(version.encode(), release.PREVIOUS.encode())
    prior = base.replace(version.encode(), b'0.15.0')
    release.check_collection(old, version=release.PREVIOUS)
    release.check_collection(base)
    rows[0]['OSBundleLibraries'][names[1]] = version
    release.check_collection(packed(), touch_dma_base=base)
    # A count alone would also accept a different provider or a change
    # to an unrelated existing edge.
    release.check_collection(packed(), touch_dma_base=old, base_version=release.PREVIOUS)
    invalid = [(packed(), None), (base, base), (old, None), (packed(), old),
               (prior, None), (packed(), prior),
               (packed().replace(version.encode(), release.PREVIOUS.encode(), 1), base)]
    for field in ('CFBundleVersion', 'CFBundleShortVersionString', 'OSBundleCompatibleVersion'):
        with patch.dict(rows[-1], {field: '0.15.0'}):
            invalid.append((packed(), base))
    with patch.dict(rows[0]['OSBundleLibraries'], {names[1]: '0.15.0'}):
        invalid.append((packed(), base))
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


def reject(label, check, *args, **kwargs):
    try:
        check(*args, **kwargs)
    except ValueError:
        return
    raise AssertionError(f'accepted {label}')


def release_matrix(base):
    versions = ('0.14.9', '0.15.0', '0.17.0', '0.17.1')
    commit = 'abcdef012345'
    with TemporaryDirectory() as tmp, patch.object(release, 'revision', return_value=commit):
        root = Path(tmp)
        apps = root/'opt/erhai/Applications'
        info = apps/'ErhaiStatus.app/Contents/Info.plist'
        info.parent.mkdir(parents=True)
        info.write_bytes(plistlib.dumps(dict(CFBundleIdentifier='org.erhai.status')))
        release.stage(apps)
        path = root/release.IDENTITY/'VERSION'
        path.parent.mkdir(parents=True)
        project, menu = (apps/'VERSION').read_bytes(), info.read_bytes()
        record = release.FIRMWARE_KEY + struct.pack('<I', len(release.BASE)) + release.BASE
        dt = release.stamp_tree(record, commit)

        def at(data, version):
            return data.replace(b'0.17.1', version.encode())

        accepted = []
        with redirect_stdout(StringIO()):
            for kc, tree, app, version in product(versions, repeat=4):
                info.write_bytes(at(menu, app))
                path.write_bytes(at(project, version))
                try:
                    release.check_collection(at(base, kc))
                    revision = release.check_version(root, at(dt, tree))
                except (AssertionError, ValueError):
                    continue
                assert revision == commit
                accepted.append((kc, tree, app, version))
        assert accepted == [('0.17.1',)*4], accepted
        for tree in (dt + dt, dt[:-1], dt.replace(commit.encode(), b'012345abcdef')):
            reject('mismatched ADT revision or property', release.check_version, root, tree)
        # A stale copy elsewhere cannot stand in for either active file.
        for active in (path, info):
            stale = active.with_name('old-' + active.name)
            active.rename(stale)
            try:
                release.check_version(root, dt)
            except FileNotFoundError as error:
                assert Path(error.filename) == active
            else:
                raise AssertionError(f'accepted missing {active.name}')
            stale.rename(active)
        for key in ('CFBundleIdentifier', 'CFBundleVersion', 'CFBundleShortVersionString',
                    'Y700ProjectURL', 'Y700Release'):
            info.write_bytes(plistlib.dumps(dict(plistlib.loads(menu), **{key: '0.15.0'})))
            reject(f'mismatched menu field {key}', release.check_version, root, dt)
    print('PASS current KC/DT/App/Project identity: 1 accepted, 252 mixed and 3 older sets refused')


def project_identity(path):
    text = path.read_text()
    lines = text.splitlines()
    assert lines[0] == release.VERSION
    for bad in (text.replace(lines[2], lines[1]), text.replace(lines[2], 'built=2026-02-29'),
                text.replace(lines[2], 'unused=1'), text.replace('series=I', 'series=J'),
                text.replace('project=', 'project=other'), text.replace(lines[1], 'commit=1234')):
        path.write_text(bad)
        reject(f'malformed Project identity {bad!r}', release.read_version, path)
    path.write_text(text)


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
    assert release.VERSION == '0.17.1' and release.SERIES == 'I'
    assert release.PREVIOUS == '0.14.9'
    assert (release.ROOT/'CANDIDATE_VERSION').read_text().strip() == release.VERSION
    assert (release.ROOT/'VERSION').read_text().strip() == '1.3.0'
    assert (release.ROOT/'UniToolKit/VERSION').read_text().strip() == '1.3.0'
    assert (release.ROOT/'y700-macos/VERSION').read_text().strip() == '0.14.0'
    touch_dependency(rows)
    commit = '123456789abc'
    reject('source version is not a firmware version', lambda: release.firmware(commit, version='1.3.0'))
    record = release.FIRMWARE_KEY + struct.pack('<I', len(release.BASE)) + release.BASE
    loader = b'firmware-version'.ljust(32, b'\0') + struct.pack('<I', 4) + b'abc\0'
    updated = release.stamp_tree(record + loader, commit)
    assert updated[36:80] == b'Y700-macOS TB322FC I v0.17.1 (123456789abc)\0'
    old = record.replace(release.BASE, release.previous_firmware())
    assert release.stamp_tree(old + loader, commit, source=release.previous_firmware()) == updated
    assert release.previous_firmware() == updated[36:80].replace(
        b'0.17.1 (123456789abc)', b'0.14.9 (5ec89c0fac51)')
    for source in (updated[36:80].replace(b'0.17.1', b'0.17.0'),
                   updated[36:80].replace(b'0.17.1', b'0.15.0'),
                   release.previous_firmware().replace(b'5ec89c0fac51', b'abcdef012345')):
        reject('unpinned build input', release.stamp_tree, record.replace(release.BASE, source),
               commit, source=source)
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
        project_identity(out/'VERSION')
        for version in ('0.14.9', '0.15.0', '0.17.0'):
            info.write_bytes(plistlib.dumps(dict(meta, CFBundleVersion=version, CFBundleShortVersionString=version)))
            before = {p: p.read_bytes() for p in out.rglob('*') if p.is_file()}
            reject('old menu', release.stage, out)
            assert before == {p: p.read_bytes() for p in out.rglob('*') if p.is_file()}
        (out/'VERSION').unlink()
        for previous in ('0.15.0', '0.17.0'):
            info.write_bytes(plistlib.dumps(dict(CFBundleIdentifier='org.erhai.status', CFBundleVersion=previous,
                                                CFBundleShortVersionString=previous)))
            reject('old menu with missing board fields', release.stage, out)
            assert not (out/'VERSION').exists()
    print('PASS Y700 I v0.17.1, bounded firmware identity, app metadata and upstream notices')


if __name__ == '__main__':
    main()
