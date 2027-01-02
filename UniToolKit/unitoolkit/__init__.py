# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Rights-Reserved: TDM reserved under EU 2019/790 Art. 4(3), subject to LICENSE
"""UniToolKit: TB322FC sensor parameter acquisition and package builder.

UniToolKit reads the sensor registry of a connected TB322FC (ADB or through
Fastboot -> 9008/EDL), builds the SSCPACK1 sensor pack and assembles local
from-zero ("full") and OTA packages.
"""
from __future__ import annotations

from pathlib import Path


# A standalone copy must never inherit a surrounding checkout's version.
__version__ = (Path(__file__).resolve().parents[1] / "VERSION").read_text(encoding="ascii").strip()
DEFAULT_PACKAGE_VERSION = "0.17.1"
PROJECT_SOURCE_VERSION = "1.3.0"
DEFAULT_SOURCE_GRAPHICS = "TM130"
if __version__ != PROJECT_SOURCE_VERSION:
    raise ValueError("UniToolKit/VERSION 与工具源码版本不一致")
__all__ = ["__version__", "DEFAULT_PACKAGE_VERSION", "PROJECT_SOURCE_VERSION", "DEFAULT_SOURCE_GRAPHICS"]
