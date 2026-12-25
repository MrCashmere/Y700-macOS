# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Host-only synthetic file and fault tests. No tablet or special-file reads."""
import errno
import json
import os
from pathlib import Path
import random
import subprocess as sp
import tempfile

HERE = Path(__file__).resolve().parent


def compile_reader(path, *flags):
    sp.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-pthread",
            "-fsanitize=address,undefined", "-fno-sanitize-recover=all", *flags,
            HERE/"ufs_read.cpp", "-o", path], check=True)


def run(program, *args, expected=0):
    p = sp.run([program, *args], text=True, capture_output=True, timeout=20)
    assert p.returncode == expected, (p.returncode, p.stdout, p.stderr)
    if expected == 2:
        assert p.stderr and not p.stdout
    else:
        return json.loads(p.stdout)


def test(tmp):
    reader = tmp/"ufs-read"
    compile_reader(reader)
    data = random.Random(700).randbytes(1 << 20)
    fixture = tmp/"sample"
    fixture.write_bytes(data)
    fixture.chmod(0o400)
    before = fixture.stat()
    for q in (1, 16):
        row = run(reader, fixture, str(q), "1027")  # Exercise a remainder across workers.
        assert row["planned"] == row["samples"] == 1027 and row["workers"] == q
        assert row["file_bytes"] == len(data) and row["block_bytes"] == 4096
        assert row["seed"] == 700 and row["nocache"] is True
        assert row["errors"] == row["errno"] == 0 and row["cpu_pct"] >= 0
        assert row["p99_us"] >= row["p95_us"] > 0 and row["elapsed_s"] > 0
        assert abs(row["iops"] * row["elapsed_s"] - row["samples"]) < 1

    os.mkfifo(tmp/"fifo")
    (tmp/"symlink").symlink_to(fixture)
    (tmp/"dirlink").symlink_to(tmp, target_is_directory=True)
    (tmp/"unaligned").write_bytes(data[:-1])
    (tmp/"small").write_bytes(data[:4096])
    with (tmp/"sparse").open("wb") as stream:
        stream.truncate(len(data))
    for path in ("fifo", "symlink", "dirlink/sample", "unaligned", "small", "sparse", "missing", ".", "/dev/null"):
        run(reader, tmp/path, "1", "1024", expected=2)
    for args in ([], ["2"], ["16x"], ["1", "-1"], ["1", "1024x"], ["16", "1048577"], ["16", "1024", "x"]):
        run(reader, fixture, *args, expected=2)

    # Exercise the measurement error path without changing the file mid-read.
    header = tmp/"short.h"
    header.write_text("#include <unistd.h>\n#define pread(fd,b,n,off) pread(fd,b,(n)-1,off)\n")
    faulty = tmp/"short-read"
    compile_reader(faulty, "-include", header)
    row = run(faulty, fixture, "16", "1024", expected=1)
    assert row["errors"] > 0 and row["errno"] == errno.EIO and row["samples"] == 0
    assert "iops" not in row and "p99_us" not in row
    assert fixture.read_bytes() == data and fixture.stat().st_mtime_ns == before.st_mtime_ns
    print("PASS random read tool on synthetic host file, Q1/Q16, invalid paths, short reads and unchanged data")


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions required")
    with tempfile.TemporaryDirectory() as directory:
        test(Path(directory).resolve())
