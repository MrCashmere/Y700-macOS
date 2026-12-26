# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Exercise the pinned GPU's actual argument readers without a kernel or MMIO."""
from pathlib import Path
import subprocess as sp
import tempfile

import lab


def readers(board, driver):
    def part(src, start, end):
        i = src.index(start)
        return src[i:src.index(end, i)]

    # Use the real getters and knob table. Only take the argument-reading
    # portions of board fill and islandStart, before the first device read.
    return "\n".join((
        board.splitlines()[0],
        part(board, "uint32_t argument(", "void fillBoard("),
        part(board, "bool bootArgument(", "// SMEM socinfo"),
        "void configure(Adreno830Board &board) { auto *b = &board;",
        part(board, "  b->render_reserve_mib =", "  b->qfprom_speedbin_offset"),
        part(board, "  Adreno830ParseKnobs(", "  sm8750_a830_note("),
        "}",
        driver.splitlines()[0],
        part(driver, "uint32_t bootArg(", "const char *stageName("),
        "uint32_t island() {",
        part(driver, "  const uint32_t want =", '  if (bootArg("sm8750-llcc-audit"'),
        "  return want;\n}",
        part(driver, 'extern "C" void adreno830_board_idle(', 'extern "C" void adreno830_board_idle_event('),
        part(driver, "void suspendConfigure(", "// The starter thread, once"),
    ))


def test():
    gpu = lab.UP/"drivers/soc/gpu"/lab.GPU
    board = (gpu/"board/Sm8750GpuBoard.cpp").read_text()
    driver = (gpu/"board"/(lab.GPU+".cpp")).read_text()
    with tempfile.TemporaryDirectory() as folder:
        tmp = Path(folder)
        (tmp/"IOKit").mkdir()
        (tmp/"IOKit/IOTypes.h").write_text("using IOReturn = int;\n")
        (tmp/"Readers.inc").write_text(readers(board, driver))
        binary = tmp/"gpu-args"
        sp.run(["clang++", "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror",
                "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                "-I", tmp, "-I", gpu/"adreno830", lab.HERE/"test_gpu_boot.cpp", "-o", binary], check=True)
        sp.run([binary], check=True, timeout=15)


if __name__ == "__main__":
    test()
