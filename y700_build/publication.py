# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Publish a completed sibling directory without replacing a concurrent destination."""
import ctypes
import os
import sys


def publish(staged, dest):
    # Plain rename can replace an empty directory created by another fetch.
    libc = ctypes.CDLL(None, use_errno=True)
    args = os.fsencode(staged), os.fsencode(dest)
    if sys.platform == "darwin":
        # Darwin sys/stdio.h, RENAME_EXCL
        result = libc.renamex_np(*args, 4)
    elif sys.platform == "linux":
        # Linux uapi/linux/{fcntl,fs}.h, AT_FDCWD and RENAME_NOREPLACE
        result = libc.renameat2(-100, args[0], -100, args[1], 1)
    else:
        raise ValueError("directory publication requires macOS or Linux")
    if result:
        code = ctypes.get_errno()
        raise OSError(code, os.strerror(code), dest)
