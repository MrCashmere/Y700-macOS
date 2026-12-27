# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Run the board's HFI peer and session model against the same TM03 video headers as the decoder."""
from pathlib import Path
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import lab
import tm03


def test(out):
    lab.require_upstream()
    video = tm03.stage_video(out)
    for name in ("stream_host", "session_host"):
        # The v0.15 peer's sparse arena avoids touching 1.5 GiB per constructor under ASan.
        src = (video/"tests"/(name+".cpp")).read_text()
        src = tm03.once(src, "std::vector<uint8_t> arena;", "ZeroPages arena;")
        if name == "session_host":
            src = tm03.once(src, "arena(kAvcArenaBytes, 0)", "arena(kAvcArenaBytes)")
        (out/(name+".cpp")).write_text('#include "ZeroPages.h"\n' + src)
        tm03.run("/usr/bin/clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror",
                 "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                 "-I", out, "-I", video, "-I", video/"vt", "-I", video/"tests",
                 "-I", tm03.SOC/"video/tests", "-I", tm03.COMMON/"log", "-I", tm03.COMMON/"mdt",
                 "-I", tm03.COMMON/"scm", "-I", tm03.COMMON/"include", out/(name+".cpp"), "-o", out/name)
        tm03.run(out/name)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        test(Path(folder).resolve()/"stage")
