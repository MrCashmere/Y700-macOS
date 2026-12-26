# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Board release identity for the combined Y700 image, separate from the E inputs."""
from datetime import datetime, timezone
import os
from pathlib import Path
import plistlib
import re
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[1]
VERSION = (ROOT / 'VERSION').read_text().strip()
# The letter describes the hardware integration, not the SemVer patch field.
SERIES = 'I'
PREVIOUS = '0.14.9'
if VERSION != '0.15.0':
    raise ValueError('Unexpected TB322FC release version')
LABEL = f'Y700-macOS {SERIES}'
REPO = 'MrCashmere/Y700-macOS'
IDENTITY = 'Library/Application Support/onepluspad-2pro-macos'
LICENSE = ROOT / 'LICENSES/LicenseRef-MITNC-1.0.txt'
FIRMWARE_KEY = b'system-firmware-version'.ljust(32, b'\0')
BASE = b'onepluspad-2pro-macos 0.14.0 (190aa67ffd30)\0'


def revision():
    # Never label a modified or unversioned source tree as a clean release.
    if (ROOT / '.git').exists():
        git = ['git', '-C', str(ROOT)]
        if not subprocess.check_output([*git, 'status', '--porcelain', '-uno']):
            return subprocess.check_output([*git, 'rev-parse', 'HEAD'], text=True).strip()[:12]
    return 'local-source'


def firmware(commit, *, version=VERSION):
    if version not in (VERSION, PREVIOUS):
        raise ValueError('Unexpected board version')
    if not re.fullmatch(r'[a-f0-9]{12}|local-source', commit):
        raise ValueError('Unexpected board revision')
    return f'Y700-macOS TB322FC {SERIES} v{version} ({commit})\0'.encode()


def stamp_tree(tree, commit, *, source=BASE):
    # Only the board identity changes. Do not touch the adjacent loader ID.
    old = FIRMWARE_KEY + struct.pack('<I', len(source)) + source
    value = firmware(commit)
    if (source not in (BASE, previous_firmware()) or tree.count(FIRMWARE_KEY) != 1 or
            tree.count(old) != 1 or len(value) != len(BASE) or len(source) != len(BASE)):
        raise ValueError('Unexpected E firmware property or board label size')
    return tree.replace(old, old[:-len(BASE)] + value)


def previous_firmware():
    # Only the original, pinned I input uses this board revision.
    return firmware('5ec89c0fac51', version=PREVIOUS)


def stage(apps):
    info = apps / 'ErhaiStatus.app/Contents/Info.plist'
    fields = plistlib.loads(info.read_bytes())
    assert fields['CFBundleIdentifier'] == 'org.erhai.status'
    fields.update(CFBundleShortVersionString=VERSION, CFBundleVersion=VERSION,
                  Y700Release=SERIES, Y700ProjectURL='https://github.com/' + REPO)
    credit = 'Copyright © 2026 MrCashmere · ' + REPO
    prior = fields.get('NSHumanReadableCopyright', '')
    if credit not in prior:
        fields['NSHumanReadableCopyright'] = credit + '\n' + prior
    info.write_bytes(plistlib.dumps(fields))
    date = (datetime.fromtimestamp(int(os.environ['SOURCE_DATE_EPOCH']), timezone.utc)
            if 'SOURCE_DATE_EPOCH' in os.environ else datetime.now(timezone.utc))
    (apps / 'VERSION').write_text(f'{VERSION}\ncommit={revision()}\nbuilt={date.date()}\n'
                                  f'project=Y700-macOS\nseries={SERIES}\n')
    upstream = (ROOT / 'y700-macos/NOTICE').read_bytes()
    (apps / 'NOTICE').write_bytes(
        (f'{LABEL} v{VERSION} · https://github.com/{REPO}\n'
         'MITNC applies to independent MrCashmere additions marked LicenseRef-MITNC-1.0.\n'
         'Earlier grants and upstream and third-party licenses are unchanged.\n\n').encode()
        + LICENSE.read_bytes() + b'\n\n' + upstream)
    for name, text in (
        ('README', 'VERSION 记录本项目版本和提交。NOTICE 收录 MrCashmere 的 MITNC 许可及上游声明。'),
        ('README.en', 'VERSION identifies the Y700 release and revision. NOTICE includes the '
                      'MrCashmere MITNC license and upstream notices.')):
        (apps / name).write_text(f'{LABEL} v{VERSION}\nhttps://github.com/{REPO}\n\n{text}\n')


def read_version(path):
    lines = path.read_text().splitlines()
    fields = dict(line.split('=', 1) for line in lines[1:])
    if (lines[0] != VERSION or fields['series'] != SERIES or fields['project'] != 'Y700-macOS'
            or len(lines) != 5):
        raise ValueError('Inconsistent Y700 project identity')
    firmware(fields['commit'])
    return fields['commit']


def collection_rows(kc):
    key = b'<key>_PrelinkInfoDictionary</key>'
    assert kc.count(key) == 1
    i = kc.index(key)
    section = kc[kc.rindex(b'<plist', 0, i):kc.index(b'</plist>', i) + len(b'</plist>')]
    return plistlib.loads(section)['_PrelinkInfoDictionary']


def dependencies(rows, local):
    edges = [(row['CFBundleIdentifier'], key, version)
             for row in rows for key, version in row.get('OSBundleLibraries', {}).items() if key in local]
    assert len(edges) == len(set(edges))
    return set(edges)


def local_drivers(rows, version=VERSION):
    entries = [row for row in rows if row['CFBundleIdentifier'].startswith('org.erhai.driver.')]
    local = {row['CFBundleIdentifier']: row for row in entries}
    assert len(entries) == len(local) == 30, 'missing or duplicate local driver'
    for name, row in local.items():
        assert row['CFBundleVersion'] == row['CFBundleShortVersionString'] == version, name
        assert row.get('OSBundleCompatibleVersion', version) == version, name
    return local


def check_collection(kc, *, touch_dma_base=None, version=VERSION, base_version=None):
    if base_version is None:
        base_version = version
    assert version in (VERSION, PREVIOUS) and base_version in (version, PREVIOUS)
    rows = collection_rows(kc)
    from usb_accessories import check
    check(rows)
    local = local_drivers(rows, version)
    deps = dependencies(rows, local)
    assert all(v == version for _, _, v in deps)
    if touch_dma_base is None:
        assert len(deps) == 47
    else:
        # DMA shares the platform SMMU owner. No other local dependency can change.
        base_rows = collection_rows(touch_dma_base)
        assert local.keys() == local_drivers(base_rows, base_version).keys()
        base = dependencies(base_rows, local)
        extra = ('org.erhai.driver.ErhaiTouch', 'org.erhai.driver.ARMPlatformStandIn', version)
        assert len(base) == 47
        assert all(v == base_version for _, _, v in base)
        normalized = {(owner, provider, version) for owner, provider, _ in base}
        assert extra not in normalized and deps == normalized | {extra}
    print('PASS', LABEL, version, len(local), 'local drivers and', len(deps), 'versioned dependencies')
