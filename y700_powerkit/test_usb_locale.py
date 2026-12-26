# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Exercise the Foundation fixture with the same main-bundle languages as ErhaiStatus."""
from pathlib import Path
import plistlib
import shutil
import subprocess as sp


def check(test):
    contents = test.parent/'MenuTests.app/Contents'
    binary = contents/'MacOS'/test.name
    binary.parent.mkdir(parents=True)
    shutil.copy2(test, binary)
    info = dict(CFBundleExecutable=test.name, CFBundleDevelopmentRegion='en',
                CFBundleLocalizations=['en','zh-Hans'], CFBundleIdentifier='org.erhai.menu-test')
    (contents/'Info.plist').write_bytes(plistlib.dumps(info))
    strings = Path(__file__).resolve().parents[1]/'y700-macos/userland/menubar'
    for lang in info['CFBundleLocalizations']:
        rel = lang+'.lproj'
        shutil.copytree(strings/rel, contents/'Resources'/rel)
    for languages, expected in [('(en)', 'en'), ('(zh-Hans)', 'zh'), ('(fr,zh-Hans,en)', 'zh'),
                                ('(fr,en,zh-Hans)', 'en'), ('(zh-Hant,en)', 'en')]:
        sp.run([binary, expected, '-AppleLanguages', languages], check=True)
