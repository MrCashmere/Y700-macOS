# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Reuse the upstream bit-level I2C, CAMSS and scatter/gather hardware model.
Only extract fixture classes. No upstream assertion suite is changed or claimed.
"""
from pathlib import Path
import sys

source = Path(sys.argv[1]).read_text()
t = source[:source.index("static void testBoard()")]


def replace(old, new):
    global t
    if old not in t:
        raise ValueError(old)
    t = t.replace(old, new)


def region(start, end, data):
    global t
    i = t.index(start)
    t = t[:i] + data + t[t.index(end, i + len(start)):]


# The lens has an 8-bit pointer and shares the rear bus.
replace("struct Slave {", """static uint8_t pmicRegs[16] = {0x82};
static bool refusePmic;
extern "C" bool y700_camera_pmic(uint8_t r, uint8_t *v, bool write) {
  CHECK(r < sizeof pmicRegs);
  if (r >= sizeof pmicRegs || refusePmic) return false;
  if (write) pmicRegs[r] = *v;
  else *v = pmicRegs[r];
  return true;
}
struct Slave {
  bool lens = false, noLens = false, wrongMode = false;
  uint8_t vcmRegs[256] = {};""")
replace("if ((shift >> 1) == address && present", """lens = !noLens && address == 0x56 && (shift >> 1) == 0x0c && (pmicRegs[14] & 16);
        if (((shift >> 1) == address || lens) && present""")
replace("if (wbytes == 0) pointer", """if (lens) {
          if (!wbytes) pointer = shift;
          else vcmRegs[pointer++ & 255] = shift;
        } else if (wbytes == 0) pointer""")
region("    const auto code=at(", "\n  }\n\n  Board()", """    return ((at(0x0202)<<8)|at(0x0203)) * ((at(0x0204)<<8)|at(0x0205)) / (rear ? 32 : 1024);""")
region("    pin(6, ", "    // CCI0", """    pin(11, 0x201, 0); pin(7, 0x201, 0); pin(126, 0x201, 0);
    pin(92, 1u << 2 | 1, 0); pin(93, 1u << 2 | 1, 0);
    for (auto line : {113u,114u,117u,118u}) pin(line, 1, 0);
""")
region("    rearSlave.address=0x36;", "    rearSlave.ready", """    rearSlave.address = 0x56; rearSlave.reg[0] = 0x38; rearSlave.reg[1] = 0xee;
    frontSlave.address = 0x31; frontSlave.reg[0x03f0] = 0x08; frontSlave.reg[0x03f1] = 0xa8;
""")
region("    if (rear) {\n      if (rearAbsent)", "  bool inRange(", """    if (!pinHigh(126) || pmicRegs[9] != 37) return false;
    if (rear) return !rearAbsent && (pmicRegs[14] & 0xc9) == 0xc9 &&
        pmicRegs[3] == 79 && pmicRegs[6] == 165 && mclkRunning(3) && pinHigh(11) &&
        at[tRearReset] >= 0 && at[tRearMclk] >= at[tRearReset] + 1000 && int64_t(now) >= at[tRearMclk] + 15000;
    return !frontAbsent && pmicRegs[14] == 0xc6 &&
        pmicRegs[4] == 99 && pmicRegs[5] == 164 && mclkRunning(4) && pinHigh(7) &&
        at[tFrontMclk] >= 0 && at[tFrontReset] >= at[tFrontMclk] + 10000 && int64_t(now) >= at[tFrontReset] + 3000;
  }
""")
region("    const bool front = gpio == 4", "    return supply", "    const bool supply = pinHigh(126) && (pmicRegs[14] & 0x40);\n")
region("      if (gpio == 175", "      if (gpio == 7", """      rearReleased = pinHigh(11);
      if (gpio == 11 && rearReleased && !wasHigh[0]) at[tRearReset] = int64_t(now);
      if (gpio == 11 && !rearReleased && wasHigh[0]) at[tRearResetLow] = int64_t(now);
""")
for before, after in [(4,117), (5,118), (115,113), (116,114)]:
    replace("gpio == "+str(before), "gpio == "+str(after))
replace("front ? 4 : 115, scl = front ? 5 : 116", "front ? 117 : 113, scl = front ? 118 : 114")
for key in ("mclkRunning", "mclkBranch"):
    replace(key+"(1)", key+"(3)")
replace("csiphyBase(5)", "csiphyBase(3)")
replace("{4u, 5u}", "{3u, 4u}")
replace("n == 4", "n == 3")
replace("n != 4 && n != 5","n != 3 && n != 4")
replace("phyOf() == 4", "phyOf() == 3")
region("                          (!rear || rcgSource", "    const uint64_t c = kCsidLite0;", """                          rcgIsXoUndivided(v(kMclkCc + mclkRcg(rear ? 3 : 4) + kRcgCfg));
""")
for k in range(4):
    replace(f"sensor.at(0x{0x3208+k:x})", f"sensor.at(0x{0x034c+k:04x})")
region("        const bool was = l.en", "\n      }\n    }\n    for (unsigned j=0;", "        l.en = cmds[i].value ? 0x80 : 0;")
region("  bool rearReset(bool high)", "  explicit TestOps(", "")
replace("f.bayer==kSm8750CameraBGGR", "f.bayer==(result.which==Sensor::rear ? kSm8750CameraGRBG : kSm8750CameraRGGB)")
replace("raw+result.frameBytes", "raw+result.liveBytes")
replace("result.height,result.frameBytes,result.exposure", "result.height,result.liveBytes,result.exposure")
replace("    ++pointer;", "    if (wrongMode && pointer == 0x034d) byte ^= 4;\n    ++pointer;")
replace("bool pll0NoLock = false,", "bool blankFirst = false, pll0NoLock = false,")
replace("k, g[k]);", "k, blankFirst && frame == 1 && y + 4 >= height ? 0 : g[k]);")
replace("unsigned gccLocks = 0,", "bool denyGcc = false;\n  unsigned gccLocks = 0,")
replace("    (take ? gccLocks", "    if (take && denyGcc) return false;\n    (take ? gccLocks")
if (Path(sys.argv[1]).parents[1] / "EldenOptics.h").exists():
    replace("struct Slave {", """struct Slave {
  const uint8_t *eeprom = nullptr;
  bool calibration = false;
  unsigned reads = 0, limit = 0;""")
    replace("if (((shift >> 1) == address || lens)", """calibration = eeprom && (shift >> 1) == 0x50 && reads < limit;
        if (((shift >> 1) == address || lens || calibration)""")
    replace("byte = reg.count(pointer) ? reg[pointer] : 0;", """if (calibration) {
      CHECK(pointer == reads && pointer < limit && wbytes == 2);
      byte = eeprom[pointer];
      ++reads;
    } else byte = reg.count(pointer) ? reg[pointer] : 0;""")
    replace("reg[pointer++] = shift;", "CHECK(!calibration); reg[pointer++] = shift;")

Path(sys.argv[2]).write_text(t)
