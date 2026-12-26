# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Exercise connector reads and the TSENS/critical part of the staged service."""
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
    current = thermal.PARAMETERS + b'\0'.join(thermal.PORTS)
    legacy = b'\0'.join(thermal.OLD)
    thermal.verify(current)
    for a, b in zip(thermal.PORTS[:2], thermal.PORTS[2:], strict=True):
        assert len(a)==len(b)
        exchanged = current.replace(a, b'@'*len(a)).replace(b, a).replace(b'@'*len(a), b)
        refusal(exchanged)
    refusal(thermal.PARAMETERS)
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
    (d/'Critical.inc').write_text(part('    bool critical = false;', '    if (doXo) {'))
    exe = d/'thermal-board'
    sp.run(['clang++', '-std=c++20', '-O1', '-Wall', '-Wextra', '-Werror',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', d,
            '-I', tm03.COMMON/'include', tm03.HERE/'test_thermal.cpp', '-o', exe], check=True)
    sp.run([exe], check=True, timeout=30)
    records(exe)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp)/'tm03'
        tm03.stage(out)
        model(out)
