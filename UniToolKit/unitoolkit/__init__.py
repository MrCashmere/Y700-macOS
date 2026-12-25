# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Rights-Reserved: TDM reserved under EU 2019/790 Art. 4(3), subject to LICENSE
"""UniToolKit: TB322FC sensor parameter acquisition and package builder.

UniToolKit reads the sensor registry of a connected TB322FC (ADB or through
Fastboot -> 9008/EDL), builds the SSCPACK1 sensor pack and assembles local
from-zero ("full") and OTA packages.
"""
from __future__ import annotations

from pathlib import Path


def _read_version() -> str:
    for candidate in (
        Path(__file__).resolve().parents[1] / "VERSION",
        Path(__file__).resolve().parents[2] / "VERSION",
    ):
        try:
            value = candidate.read_text().strip()
        except OSError:
            continue
        if value:
            return value
    return "0.1.0"


__version__ = _read_version()
__all__ = ["__version__"]
