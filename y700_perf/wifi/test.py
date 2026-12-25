# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Compare two TX entry points in one host binary without rebuilding a kext."""
from pathlib import Path
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
TREE = HERE.parents[1] / "y700-macos"
WIFI = TREE / "drivers/soc/wifi"
DRIVER = WIFI / "Sm8750Wifi"


def function(source, signature):
    if source.count(signature) != 1:
        raise ValueError(f"Expected a unique driver entry point for {signature}")
    start = source.index(signature)
    return source[start:source.index("\n}\n", start) + 3]


def generate():
    source = (DRIVER / "Sm8750Wifi.cpp").read_text()
    offer = function(source, "template <class Copy>\nstatic int offerFrame(")
    send = function(source, 'extern "C" int sm8750_wifi_net_send_mbuf(')
    old = """  uint8_t header[kNativeEapolHeaderBytes] = {};
  const uint32_t headerBytes = length < sizeof header ? length : uint32_t(sizeof header);
  if (mbuf_copydata(packet, 0, headerBytes, header) != 0) {
    __atomic_add_fetch(&gNetSendSize, 1u, __ATOMIC_RELAXED);
    return EMSGSIZE;
  }"""
    new = """  uint8_t scratch[kNativeEapolHeaderBytes];
  const uint32_t headerBytes = length < sizeof scratch ? length : uint32_t(sizeof scratch);
  const auto *header = mbuf_len(packet) >= headerBytes
                         ? static_cast<const uint8_t *>(mbuf_data(packet)) : nullptr;
  if (!header) {
    if (mbuf_copydata(packet, 0, headerBytes, scratch) != 0) {
      __atomic_add_fetch(&gNetSendSize, 1u, __ATOMIC_RELAXED);
      return EMSGSIZE;
    }
    header = scratch;
  }"""
    if send.count(old) != 1:
        raise ValueError("TX header path changed, review the experiment")
    candidate = send.replace(old, new).replace("sm8750_wifi_net_send_mbuf", "send_view")
    return offer + send + candidate


def test(out):
    (out / "send.inc").write_text(generate())
    subprocess.run([sys.executable, "-B", WIFI / "board-header.py", TREE / "boards/erhai/board.toml",
                    out / "ErhaiWifiBoard.h"], check=True)
    subprocess.run(["clang++", "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                    "-I", out, "-I", DRIVER, HERE / "tx.cpp", "-o", out / "tx"], check=True)
    subprocess.run([out / "tx"], check=True, timeout=20)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        test(Path(directory))
