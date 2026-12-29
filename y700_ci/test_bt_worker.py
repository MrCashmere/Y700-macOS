# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Exercise both post-pump FIFO reads with the receiving UART and tty implementations."""
import os
from pathlib import Path
import subprocess as sp
import tempfile
import tomllib

HERE = Path(__file__).resolve().parent
BOARD = HERE.parent/"y700-macos"
BT = BOARD/"drivers/soc/bluetooth"


def part(source, start, end):
    if source.count(start) != 1:
        raise ValueError("Bluetooth source changed at "+start)
    pos = source.index(start)
    return source[pos:source.index(end, pos)]


def render(driver, tty, test, *, staged=False):
    body = (HERE/"test_bt_fifo.inc").read_text()
    fields = {
        "BOARD": part(test, '#include "BtBringup.h"', "static uint8_t gStream"),
        "TTY": (part(tty, "struct bt_termios64 {", "/* Kernel STARTUP") +
                part(tty, "static struct {\n    int major;", "} bt_tty=") + "} bt_tty;\n" +
                part(tty, "volatile uint32_t qbt_transport_drain_waiters;", "static inline void bt_tty_count") +
                part(tty, "static void bt_kick(", "/* Asks the worker") +
                tty[tty.index("void qbt_transport_power_result("):]),
        "OPTIONS": part(driver, "Options bringupOptions(", "// ---"),
        "MEMBERS": part(driver, "  void run();", " public:"),
        "ITERATION": part(driver, "    bool slept = false, fastYield = false;", "    if (!slept) {"),
        "DRIVER": (part(driver, "uint8_t gStream[QBT_TTY_FIFO_BYTES", "\n}") + "\n" +
                   part(driver, "void Sm8750Bluetooth::linkEvent(", "void Sm8750Bluetooth::survey()")),
    }
    if staged:
        fields["MEMBERS"] += "  void tearDownRadio(int err);\n"
        fields["DRIVER"] += part(driver, "void Sm8750Bluetooth::tearDownRadio(", "// Off: whatever runs")
    for name, source in fields.items():
        tag = f"// @{name}@"
        if body.count(tag) != 1:
            raise ValueError("test template changed at "+tag)
        body = body.replace(tag, source)
    if staged:
        body = '#define Y700_STAGED_BT 1\n#include "H4TxPolicy.h"\n' + body
    return body


def main(board=BOARD):
    bt = board/"drivers/soc/bluetooth"
    worker, = bt.glob("*Bluetooth.cpp")
    suite = tomllib.loads((board/"tests/host-tests.toml").read_text())
    command, = [r["run"] for r in suite["test"] if r["name"] == "bluetooth-sleep-resume"]
    src = "drivers/soc/bluetooth/tests/sleep_resume_host.cpp"
    if (command.count(src) != 1 or "-fsanitize=address,undefined" not in command
            or "-fno-sanitize-recover=all" not in command):
        raise ValueError("Bluetooth host recipe changed")
    with tempfile.TemporaryDirectory() as out:
        source = render(worker.read_text(), (bt/"QbtTty.c").read_text(), (board/src).read_text(), staged=board != BOARD)
        (Path(out)/"worker.cpp").write_text(source)
        run = command.replace(src, '"$OUT/worker.cpp"')
        sp.run(["bash", "-euo", "pipefail", "-c", run], cwd=board, env=dict(os.environ, OUT=out), check=True)


if __name__ == "__main__":
    import sys
    main(Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else BOARD)
