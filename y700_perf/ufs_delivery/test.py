# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build two isolated host copies of the FC completion queue. Never stage a kernel."""
from hashlib import sha256
from pathlib import Path
from shutil import copyfile
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
SOURCE = HERE.parents[1] / "y700-macos/drivers/soc/ufs"


def with_empty_hint(source):
    # Only bypass the *next* lock after a callback. The first pop of every
    # scheduled worker and all accesses to the ring still take lockIrq.
    edits = [
        ("  unsigned readyHead = 0, readyTail = 0;",
         "  unsigned readyHead = 0, readyTail = 0;\n"
         "  bool pending = false;"),
        ("    readyTail = next;",
         "    const bool wasEmpty = readyHead == readyTail;\n"
         "    readyTail = next;\n"
         "    if (wasEmpty) __atomic_store_n (&pending, true, __ATOMIC_RELEASE);"),
        ("    readyTail = 0;",
         "    readyTail = 0;\n"
         "    __atomic_store_n (&pending, false, __ATOMIC_RELEASE);"),
        ("      readyHead = (readyHead + 1U) % kReadyCap;",
         "      readyHead = (readyHead + 1U) % kReadyCap;\n"
         "      if (readyHead == readyTail) __atomic_store_n (&pending, false, __ATOMIC_RELEASE);"),
        ("      ++delivered;",
         "      ++delivered;\n"
         "      if (!__atomic_load_n (&pending, __ATOMIC_ACQUIRE)) break;"),
    ]
    for before, after in edits:
        if source.count(before) != 1:
            raise ValueError(f"unexpected queue source at {before}")
        source = source.replace(before, after)
    return source


def run():
    source = (SOURCE / "UfsAsyncQueue.h").read_bytes()
    if sha256(source).hexdigest() != "826942a4307d0fcdd959e8f83f983bc20229f3f95bba294050e5f7662e1a9ee3":
        raise ValueError("review the changed UfsAsyncQueue.h before staging")
    for hint in (0, 1):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp)
            (out / "tests").mkdir()
            for filename in ("tests/async_queue.cpp", "UfsCpuQos.h", "RootTransportLayout.h"):
                copyfile(SOURCE / filename, out / filename)
            (out / "UfsAsyncQueue.h").write_bytes(with_empty_hint(source.decode()).encode() if hint else source)
            print("compile", "empty-hint" if hint else "control", flush=True)
            subprocess.run(["clang++", "-std=c++17", "-O1", "-pthread", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "-I", out, f"-DUSE_HINT={hint}", HERE / "delivery.cpp", "-o", out / "test"],
                           check=True, timeout=60)
            subprocess.run([out / "test"], check=True, timeout=30)

    # Keep the sanitizer builds above independent of the stack measurement.
    with tempfile.TemporaryDirectory() as tmp:
        # Same host compile and run budgets as the delivery tests above (e43bd75).
        probe = Path(tmp) / "stack"
        subprocess.run(["clang++", "-std=c++17", "-O2", "-fno-inline", "-pthread", "-Wall", "-Wextra", "-Werror",
                        "-I", SOURCE, HERE / "test_stack.cpp", "-o", probe], check=True, timeout=60)
        subprocess.run([probe], check=True, timeout=30)


if __name__ == "__main__":
    run()
