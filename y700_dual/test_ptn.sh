#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -euo pipefail
cd "$(dirname "$0")"
out=$(mktemp -d "/private/tmp/y700-ptn.XXXXXXXX")
trap 'rm -rf "$out"' EXIT
/usr/bin/clang++ -std=c++17 -O1 -Wall -Wextra -Werror -pthread -fsanitize=address,undefined \
    -fno-sanitize-recover=all test_ptn.cpp -o "$out/test"
"$out/test"
export PATH="$PWD/../../bin:$PATH"
mkdir "$out/Sm8750Dwc3"
cp ../../work/native-kexts/Sm8750Dwc3/Sm8750Dwc3.o "$out/Sm8750Dwc3/"
python3 -B - "$out" <<'PY'
import sys
from pathlib import Path
import board
out=Path(sys.argv[1])
board.dwc(out,out)
s=(out/'Y700Dwc.cpp').read_text()
release=s[s.index('bool handoffRelease()'):s.index('void handoffPark()')]
assert release.index('y700Quiesce(') < release.index('if (!halted)') < release.index('repeaterMode(true)') < release.index('handoffSet(kHoReleased)')
assert s.count('repeaterMode(false)')==1 and 'repeaterTuning(' not in s
assert 'coldSpmiWrite(kRepeaterPpid' not in s
assert 'y700DpPermit(false);\n        const bool ok = coldRestart(sim, why);\n        y700DpPermit(ok);' in s
assert s.count('y700DpPermit(true);')==2
assert 'if (ask == kAskOn) y700DpReadable = gResumeReady;' in s
glue=s[s.index('bool clocksOn('):s.index('// Every QSCRATCH write:')]
query=s[s.index('extern "C" uint32_t y700_dp_usb_config(void)'):]
(out/'query.inc').write_text(glue+query)
PY
cat > "$out/query.cpp" <<'CPP'
// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include "UsbSleep.h"
#include "UsbHandoff.h"
using namespace sm8750usb;
using namespace sm8750hw;
static UsbSleep gSleep(false);
static unsigned gSleepAsk, gHandoffState=kHoDevice, reads, clocks;
static constexpr unsigned kAskNone=0;
static bool y700DpReadable, locked, transition;
static int mutex, *gSleepLock;
static struct Mapping { uintptr_t va; } gGccUsb,gQs;
static unsigned broken, raw=0xd;
static bool IOLockTryLock(int *p) {
    assert(p==&mutex);
    if (locked) return false;
    return locked=true;
}
static void IOLockUnlock(int *p) { assert(p==&mutex && locked); locked=false; }
static uint32_t gcc(uint32_t off) {
    assert(locked && gSleep.state()==SleepState::awake && gGccUsb.va && gQs.va);
    ++clocks;
    if (off==kGccUsb30Gdsc) return off==broken ? 0 : kGdscPwrOn;
    if (off==kGccUsb30Bcr) return off==broken;
    return off==broken ? kCbcrClkOff : kCbcrClkEnable;
}
static uint32_t rd32(uintptr_t addr) {
    assert(locked && gQs.va && addr==gQs.va+kQsGeneralCfg);
    ++reads;
    if (transition) gHandoffState=kHoReclaiming;
    return raw;
}
#include "query.inc"
int main() {
    auto reject=[] {
        const auto before=reads;
        const bool busy=locked;
        assert(y700_dp_usb_config()==~0u && reads==before && locked==busy);
    };
    reject();
    gSleepLock=&mutex;
    reject();
    y700DpReadable=true;
    reject();
    gGccUsb.va=0x1000;
    reject();
    gQs.va=0x2000;
    gGccUsb.va=0;
    reject();
    gGccUsb.va=0x1000;
    locked=true;
    reject();
    locked=false;
    for (auto state:{kHoStarting,kHoReleasing,kHoReclaiming,kHoFailed,kHoUnsafe}) {
        gHandoffState=state;
        reject();
    }
    assert(!clocks);
    for (auto state:{kHoDevice,kHoReleased,kHoOff}) {
        gHandoffState=state;
        y700DpReadable=false;
        reject();
        y700DpReadable=true;
        gSleepAsk=1;
        reject();
        gSleepAsk=0;
        gSleep.off(state!=kHoReleased,false,false);
        reject();
        gSleep.on(true);
        for (auto gate:{kGccUsb30Bcr,kGccUsb30Gdsc,kGccUsb30Master,kGccCfgNocUsb3Axi,
                        kGccAggreUsb3Axi,kGccUsb30Sleep,kGccUsb30MockUtmi}) {
            broken=gate;
            reject();
        }
        broken=0;
        for (auto val:{4u,0xdu,0x10du}) {
            raw=val;
            auto before=reads;
            assert(y700_dp_usb_config()==val && reads==before+1 && !locked);
        }
        transition=true;
        assert(y700_dp_usb_config()==~0u && !locked);
        transition=false;
    }
    puts("PASS DWC3 read-only QSCRATCH snapshot, device and host loan, sleep/clock/reset/map/transition guards");
}
CPP
/usr/bin/clang++ -std=c++17 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -fno-sanitize-recover=all -I../y700-macos/drivers/soc/usb/Sm8750Dwc3 "$out/query.cpp" -o "$out/query"
"$out/query"
bash ../y700_headset/build.sh "$out"
llvm-nm -g "$out/Sm8750Dwc3/Sm8750Dwc3.o" > "$out/provider"
llvm-nm -g "$out/Y700Accessory.o" > "$out/client"
grep -Eq ' [SB] _y700_se5_active$' "$out/provider"
grep -Eq ' T _y700_dp_usb_config$' "$out/provider"
grep -Eq ' U _y700_se5_active$' "$out/client"
echo 'PASS arm64e DWC3 release order and shared SE5 provider/consumer'
