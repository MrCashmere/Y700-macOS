# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""The E image is the only source of desktop graphics files."""
extensions = 'System/Library/Extensions/'
bundle = 'NativeAdrenoMetal.bundle/Contents/'
marker = 'NativeAdrenoMetal.publish'
plugin = bundle + 'MacOS/NativeAdrenoMetal'
legacy = extensions + bundle + 'MacOS/libvulkan_freedreno.dylib'


def check(root):
    assert not any((root/'opt/erhai/libexec').glob('y700-g*'))
    assert not any(root.rglob(marker))
    assert (root/legacy).is_file() and (root/extensions/plugin).is_file()
