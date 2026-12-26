# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Exercise connector reads and the actual staged poll and publication methods."""
from pathlib import Path
import os
import subprocess as sp
import tempfile
from unittest.mock import patch

import tm03
import thermal


def refusal(data, archive=None):
    try:
        thermal.verify(data, archive)
    except ValueError:
        return
    raise AssertionError('unexpected thermal image accepted')


def records(exe):
    data = exe.read_bytes()
    assert data.count(thermal.TAG) == 1 and thermal.PARAMETERS in data
    current = thermal.PARAMETERS + b'\0'.join(thermal.PORTS) + b'\0thermal-raw-state\0thermal_smooth\0'
    current += b'interactive_floor_mode\0up_rate_limit_us\0down_rate_limit_us\0'
    legacy = b'\0'.join(thermal.OLD)
    thermal.verify(current)
    for a, b in zip(thermal.PORTS[:2], thermal.PORTS[2:], strict=True):
        assert len(a)==len(b)
        exchanged = current.replace(a, b'@'*len(a)).replace(b, a).replace(b'@'*len(a), b)
        refusal(exchanged)
    refusal(thermal.PARAMETERS)
    for control in thermal.CONTROLS:
        refusal(current.replace(control.encode(), b''))
    refusal(current.replace(b'thermal-raw-state', b''))
    refusal(legacy)
    refusal(current + legacy)
    refusal(current + thermal.PARAMETERS)
    for port in thermal.PORTS:
        refusal(current.replace(port, b''))
    for i in range(len(thermal.TAG), len(thermal.PARAMETERS), 4):
        # Keep the names and corrupt only a trip, hysteresis or ADC field.
        bad = bytearray(current)
        bad[i] ^= 1
        refusal(bad)
    pins = thermal.evidence.baseline()['boot_sha256']
    with patch.dict(os.environ, Y700_TM03_PANEL_144='', Y700_TOUCH_VARIANT=''):
        for name, digest in pins.items():
            thermal.verify(legacy, (name,digest))
            refusal(current, (name,digest))
            refusal(legacy, (name,'0'*64))
            refusal(legacy, ('safe' if name=='base' else 'base',digest))
            for key in ('Y700_TM03_PANEL_144','Y700_TOUCH_VARIANT'):
                with patch.dict(os.environ, {key:'1'}):
                    refusal(legacy, (name,digest))
    print('PASS compiled trip record, single-field mutations, mixed boards and exact historical profiles')


def model(folder):
    header, = folder.rglob('ErhaiThermalConnectors.h')
    data = header.read_text()
    for row in ('"usb1-connector", "usb1_con_therm_adc", "", 0x747, Gen::gen4, 340, 200, Role::connector}',
                '"usb2-connector", "usb2_con_therm_adc", "", 0x147, Gen::gen3, 1360, 200, Role::connector2}'):
        if data.count(row) != 1:
            raise ValueError('wrong connector in staged thermal header: '+row)
    d = header.parent
    source = (d/'Sm8750Thermal.cpp').read_text()

    def part(start, end):
        i = source.index(start)
        return source[i:source.index(end, i)]

    store = part('struct ConnectorReading {', 'void halt(')
    query = part('extern "C" int sm8750_thermal_connector(', 'extern "C" void sm8750_cpu_input_boost(')
    (d/'Connector.inc').write_text(store + query)
    read = part('void Sm8750Thermal::readConnectors()', 'void Sm8750Thermal::applyClassPolicy()')
    (d/'Reader.inc').write_text(read.replace('Sm8750Thermal::', ''))
    controls = part('constexpr unsigned kThermalPeriodMs', 'uint64_t nowUs(')
    controls += part('uint64_t rateTicks(', 'void setArray(')
    controls += 'void initRates() {\n' + part('    publishRate(&upRateLimitUs,', '    for (auto *oid : controls)') + '}\n'
    (d/'Controls.inc').write_text(controls)
    methods = part('    envelope::GpuVote gpuVote{};', '    int publishedThermalState')
    methods += part('void Sm8750Thermal::publishThermalPressure(', 'void Sm8750Thermal::scaleCpu(')
    methods += part('void Sm8750Thermal::poll()', 'void Sm8750Thermal::cleanup()')
    methods += 'void resetPressure() {\n' + part('    if (gpuVote.acceptedKhz) gpuCeiling(0);', '    cleanup();\n    IOService::stop')
    (d/'Poll.inc').write_text(methods.replace('Sm8750Thermal::', '') + '}\n')
    exe = d/'thermal-board'
    sp.run(['clang++', '-std=c++20', '-O1', '-Wall', '-Wextra', '-Werror',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', d,
            '-I', tm03.COMMON/'include', tm03.HERE/'test_thermal.cpp', '-o', exe], check=True)
    sp.run([exe], check=True, timeout=30)
    records(exe)
    for name in ('pressure_filter','thermal_tuning'):
        sp.run(['clang++', '-std=c++20', '-O1', '-Wall', '-Wextra', '-Werror',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', d,
                '-I', tm03.COMMON/'include', d/'tests'/(name+'.cpp'), '-o', d/name], check=True)
        sp.run([d/name], check=True, timeout=30)
    import test_governor
    test_governor.model(d)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp)/'tm03'
        tm03.stage(out)
        model(out)
