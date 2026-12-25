# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Rights-Reserved: TDM reserved under EU 2019/790 Art. 4(3), subject to LICENSE
"""Read the persist partition from a Qualcomm 9008 (EDL) device through qdl."""
from __future__ import annotations

import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile

SECTOR = 4096
GPT_HEAD_SECTORS = 6
MAX_GPT_BYTES = 1 << 20
MAX_PERSIST_BYTES = 128 << 20


class EdlError(RuntimeError):
    """Raised when qdl is missing or a 9008 read fails."""


def find_qdl(explicit: str | os.PathLike | None = None) -> str:
    for candidate in (explicit, os.environ.get("UNITOOLKIT_QDL"), shutil.which("qdl")):
        if candidate:
            return str(candidate)
    raise EdlError(
        "qdl not found; install qdl (v2.9+, supports `qdl ... read <addr> <file>`) "
        "or pass --qdl"
    )


def _run(argv, timeout: float, log=None):
    if log:
        log("$ " + " ".join(str(item) for item in argv))
    try:
        return subprocess.run(
            [str(item) for item in argv],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=timeout,
        )
    except FileNotFoundError as error:
        raise EdlError(f"executable not found: {argv[0]}") from error
    except subprocess.TimeoutExpired as error:
        raise EdlError(f"timed out after {timeout:.0f}s: {argv[0]}") from error


def parse_gpt_persist(head: bytes) -> tuple[int, int] | None:
    """Return ``(first_sector, sector_count)`` for the ``persist`` GPT entry."""
    if len(head) < 2 * SECTOR:
        return None
    header = head[SECTOR:2 * SECTOR]
    if header[:8] != b"EFI PART":
        return None
    entry_lba = struct.unpack_from("<Q", header, 72)[0]
    count = struct.unpack_from("<I", header, 80)[0]
    size = struct.unpack_from("<I", header, 84)[0]
    if size < 128 or count > 4096 or entry_lba * SECTOR >= len(head):
        return None
    for index in range(count):
        offset = entry_lba * SECTOR + index * size
        if offset + size > len(head):
            break
        entry = head[offset:offset + size]
        if entry[:16] == b"\0" * 16:
            continue
        first, last = struct.unpack_from("<QQ", entry, 32)
        try:
            name = entry[56:128].decode("utf-16-le", "ignore").split("\0", 1)[0]
        except UnicodeDecodeError:
            continue
        if name == "persist" and last >= first:
            return first, last - first + 1
    return None


def _qdl_read(
    qdl: str,
    programmer: Path,
    address: str,
    out_path: Path,
    serial: str | None,
    timeout: float,
    log=None,
) -> None:
    argv = [qdl, "-s", "ufs"]
    if serial:
        argv += ["-S", serial]
    argv += [str(programmer), "read", address, str(out_path)]
    result = _run(argv, timeout=timeout, log=log)
    if result.returncode != 0:
        detail = (result.stderr or result.stdout).strip()[-400:]
        raise EdlError(f"qdl read {address} failed (exit {result.returncode}): {detail}")
    if not out_path.is_file():
        raise EdlError(f"qdl did not create {out_path}")


def _read_gpt_head(
    qdl: str,
    programmer: Path,
    workdir: Path,
    serial: str | None,
    timeout: float,
    log=None,
) -> bytes:
    head_path = workdir / "gpt_head.bin"
    _qdl_read(qdl, programmer, f"0/0+{GPT_HEAD_SECTORS}", head_path, serial, timeout, log)
    head = head_path.read_bytes()
    if len(head) >= 2 * SECTOR and head[SECTOR:SECTOR + 8] == b"EFI PART":
        entry_lba = struct.unpack_from("<Q", head, 72)[0]
        count = struct.unpack_from("<I", head, 80)[0]
        size = struct.unpack_from("<I", head, 84)[0]
        needed = entry_lba * SECTOR + count * size
        if 0 < needed <= MAX_GPT_BYTES and needed > len(head):
            sectors = (needed + SECTOR - 1) // SECTOR
            _qdl_read(qdl, programmer, f"0/0+{sectors}", head_path, serial, timeout, log)
            head = head_path.read_bytes()
    return head


def read_persist(
    out_path: str | os.PathLike,
    *,
    programmer: str | os.PathLike,
    qdl: str | None = None,
    serial: str | None = None,
    timeout: float = 600.0,
    log=None,
) -> Path:
    """Read LUN0 ``persist`` into ``out_path`` using qdl and the Firehose programmer."""
    programmer = Path(programmer)
    if not programmer.is_file():
        raise EdlError(f"Firehose programmer not found: {programmer}")
    executable = find_qdl(qdl)
    destination = Path(out_path)
    if destination.exists():
        raise EdlError(f"refusing to overwrite {destination}")
    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=destination.parent, prefix=".edl-") as temp:
        try:
            head = _read_gpt_head(executable, programmer, Path(temp), serial, timeout, log)
            found = parse_gpt_persist(head)
        except EdlError as error:
            if log:
                log(f"GPT read did not succeed ({error}); falling back to partition name 0/persist")
            found = None
        if found:
            start, count = found
            _qdl_read(
                executable, programmer, f"0/{start}+{count}", destination, serial, timeout, log
            )
        else:
            _qdl_read(executable, programmer, "0/persist", destination, serial, timeout, log)
    size = destination.stat().st_size
    if not 0 < size <= MAX_PERSIST_BYTES:
        destination.unlink(missing_ok=True)
        raise EdlError(f"unexpected persist partition size: {size} bytes")
    return destination


def reset_device(
    qdl: str | None = None,
    programmer: str | os.PathLike | None = None,
    serial: str | None = None,
    log=None,
) -> None:
    """Ask the device to leave 9008 through qdl reset (best effort)."""
    executable = find_qdl(qdl)
    result = _run([executable, "reset"], timeout=60, log=log)
    if result.returncode != 0 and programmer:
        argv = [executable, "-s", "ufs"]
        if serial:
            argv += ["-S", serial]
        argv += [str(programmer), "reset"]
        result = _run(argv, timeout=60, log=log)
    if result.returncode != 0:
        detail = (result.stderr or result.stdout).strip()[-300:]
        raise EdlError(f"qdl reset failed: {detail}")
