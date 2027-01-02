# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""A separate source-only FC thermal stage, leaving the historical image builder untouched."""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess as sp
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
LEGACY = "c5dee36fa8637bc6b558168fc0609f5ae8750547"
SYSTEM = "58fbb28c3de8e10b79753f79461ecf30169f9f17"
ELDEN = "7852d821cf7c3cbd8ce0e70f8d89fdf22c5aaf76"

def checked_git(p, revision):
    p = Path(p).resolve(strict=True)
    if sp.check_output(["git", "-C", p, "rev-parse", "HEAD"], text=True).strip() != revision:
        raise ValueError(f"unexpected input commit: {p}")
    if sp.check_output(["git", "-C", p, "status", "--porcelain", "--untracked-files=all"]):
        raise ValueError(f"dirty input: {p}")
    return p

def migrate(d):
    d = Path(d)
    file = d / "Sm8750Thermal.cpp"
    text = file.read_text()
    def replace(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError(f"unexpected FC thermal source at {old!r}")
        text = text.replace(old, new)
    def span(first, last, new):
        start = text.index(first)
        end = text.index(last, start + len(first))
        replace(text[start:end], new)

    replace('#include "ThermalEnvelope.h"', '#include "ThermalEnvelope.h"\n#include "FcTelemetry.h"')
    replace('    int hottestDeciC[3] = {-2049, -2049, -2049};   // the passive zones of CPU cluster 0, CPU cluster 1 and the GPU\n', '')
    replace('    if (peakCpuDeciC > -2049)\n        setProperty("hottest-cpu-deci-c", uint64_t(uint32_t(peakCpuDeciC)), 32);',
            '    y700telemetry::PollReadings::publish(*this, "hottest-cpu-deci-c", peakCpuDeciC);')
    span('    int current = -1;\n    int readStatus = 0;\n    if (fcGet[d].ready())',
         '    if (!status && current == int(dom.count - 1)',
         '''    // Read the firmware level and software target inside one fast-channel guard.
    const auto sample = y700telemetry::readLevels(fcGet[d].ready(), schedState.fcLock[d] != nullptr,
        schedState.fcSet[d].ready() && dom.canSet, ceiling,
        [&](auto read) { FcGuard guard(schedState.fcLock[d]); read(); },
        [&](int &level) { return scmi::fastLevelGet(fcGet[d], dom, level); },
        [&](int &level) { return scmi::levelGet(channel, dom, d, level); },
        [&] { return __atomic_load_n(&ds.nextLevel, __ATOMIC_RELAXED); });
    const int current = sample.current;
    const unsigned publishedTarget = sample.target;
    if (!status) status = sample.status;
    residencyLevel[d] = (!status && current >= 0) ? current : -1;

''')
    span('    if (hottestDeciC[d] > -2049) {', '    snprintf(name, sizeof(name), "cpu%u-boost-samples"', '')
    replace('    bool critical = false;', '    bool critical = false;\n    y700telemetry::PollReadings readings;')
    replace('int peak = -2049, passivePeak = -2049;', 'int peak = y700telemetry::Missing;')
    span('            uint32_t reads[3] = {}, raw = 0;', '            if (temp > peak)',
         '''            const int temp = y700telemetry::readTsens([&] { return tm[c].read(0xa0 + 4 * s); });
            if (temp == y700telemetry::Missing) continue;
''')
    replace('            if (c < 3 && s >= 1 && s <= erhai::tsens[c].passiveLast && temp > passivePeak) passivePeak = temp;',
            '            readings.accept(c, s, erhai::tsens[c].passiveLast, temp);')
    replace('        if (c < 3 && passivePeak > -2049) hottestDeciC[c] = passivePeak;\n', '')
    # This executes before the critical branch, without changing any of its steps.
    replace('    if (critical) {\n        zones.endTick();',
            '    readings.publishDomains(*this);\n    if (critical) {\n        zones.endTick();')
    replace('    if (hottestDeciC[2] > -2049) setProperty("gpu-temp-deci-c", uint64_t(uint32_t(hottestDeciC[2])), 32);\n    const int peakCpu = hottestDeciC[0] > hottestDeciC[1] ? hottestDeciC[0] : hottestDeciC[1];',
            '    const int peakCpu = readings.cpuPeak();')
    replace('sm8750_thermal_state, hottestDeciC[0], hottestDeciC[1], zones.cdev[0].state, zones.cdev[1].state,\n              hottestDeciC[2], gpuState, gpuCap);',
            'sm8750_thermal_state, readings.domain[0], readings.domain[1], zones.cdev[0].state, zones.cdev[1].state,\n              readings.domain[2], gpuState, gpuCap);')
    if 'hottestDeciC' in text:
        raise ValueError("unexpected stale temperature references")
    # Legacy critical trip and halt paths are preserved; aggregate critical
    # threshold is explicitly the original critical-state indicator.
    shutil.copyfile(HERE / "FcTelemetry.h", d / "FcTelemetry.h")
    file.write_text(text)

def stage_fc(system, out, *, legacy, elden):
    system = checked_git(system, SYSTEM)
    legacy = checked_git(legacy, LEGACY)
    elden = checked_git(elden, ELDEN)
    out = Path(out).resolve()
    if out.exists() or any(out.is_relative_to(p) for p in (system, legacy, elden, ROOT)):
        raise ValueError("new output outside inputs required")
    sys.path.insert(0, str(ROOT / "y700_turnipmetal"))
    import thermal
    old = os.environ.get("Y700_ELDEN_SOURCE")
    try:
        os.environ["Y700_ELDEN_SOURCE"] = str(elden)
        out.mkdir(parents=True)
        thermal.stage(out, legacy)
    finally:
        if old is None: os.environ.pop("Y700_ELDEN_SOURCE", None)
        else: os.environ["Y700_ELDEN_SOURCE"] = old
    shutil.copyfile(out / "thermal" / "Sm8750Thermal.cpp", out / "Sm8750Thermal.before.cpp")
    migrate(out / "thermal")
    return out / "thermal"
