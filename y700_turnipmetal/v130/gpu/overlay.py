# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Apply the FC policy hook only to the exact reviewed G130 source."""
import hashlib
from pathlib import Path

HERE = Path(__file__).resolve().parent

def sha(data):
    return hashlib.sha256(data).hexdigest()

def replace_once(text, old, new):
    if text.count(old) != 1:
        raise ValueError("G130 capability policy preimage changed: " + old[:80])
    return text.replace(old, new)

def apply(graphics: Path):
    driver = graphics / "driver"
    path = driver / "Capabilities.mm"
    data = path.read_bytes()
    if sha(data) != PREIMAGE:
        raise ValueError("G130 capability policy file digest mismatch")
    text = data.decode()
    text = replace_once(text, '#include <stdlib.h>', '#include <stdlib.h>\n#include "FcCapabilityPolicy.h"')
    text = replace_once(text, 'return !strcmp(getprogname(), "WindowServer");', 'return fc130gpu::compositor(getprogname());')
    text = replace_once(text,
        'if (family >= MTLGPUFamilyApple4 && family <= MTLGPUFamilyApple7 && isCompositor()) return NO;\n    return std::ranges::find(families, family) != std::end(families);',
        'return fc130gpu::supportsFamily(isCompositor(), family, families, MTLGPUFamilyApple4, MTLGPUFamilyApple7);')
    text = replace_once(text,
        'static constexpr uint8_t apple[] = {1, 2, 1, 2, 3, 1, 2, 3, 1, 2, 3, 4, 1, 2, 3, 4, 5};\n    if (set < std::size(apple)) return [self supportsFamily:MTLGPUFamily(1000 + apple[set])];\n    return set >= 10000 && set <= 10005;',
        'return fc130gpu::supportsFeatureSet(set, [self](unsigned family) { return [self supportsFamily:MTLGPUFamily(family)]; });')
    text = replace_once(text, 'return !isCompositor();', 'return fc130gpu::supportsXR10(isCompositor());')
    header = driver / "FcCapabilityPolicy.h"
    if header.exists():
        raise ValueError("G130 FC policy destination already exists")
    header.write_bytes((HERE / "FcCapabilityPolicy.h").read_bytes())
    path.write_text(text)
    import importlib.util
    spec=importlib.util.spec_from_file_location("fc130gpu_fixture", HERE/"fixture.py")
    fixture=importlib.util.module_from_spec(spec);spec.loader.exec_module(fixture)
    return {**{str(p.relative_to(graphics)): sha(p.read_bytes()) for p in (path, header)}, **fixture.apply(graphics)}

PREIMAGE = "8ff4cf81052c7112a6b2e8861077c8b8a50fd34d1d70c7554eec8c73e7a43106"
