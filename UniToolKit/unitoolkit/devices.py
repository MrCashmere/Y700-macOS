# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Rights-Reserved: TDM reserved under EU 2019/790 Art. 4(3), subject to LICENSE
"""Connected device discovery and mode transitions: ADB, Fastboot and 9008 (EDL)."""
from __future__ import annotations

from dataclasses import dataclass
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time

EDL_VENDOR = 0x05C6
EDL_PRODUCT = 0x9008
EDL_VENDOR_HEX = "05c6"
EDL_PRODUCT_HEX = "9008"


class DeviceError(RuntimeError):
    """Raised when a connected device cannot be found or moved to 9008."""


@dataclass(frozen=True)
class Device:
    serial: str
    mode: str  # "adb" | "fastboot" | "edl"
    state: str = "ok"  # "ok", "unauthorized", "offline", ...
    detail: str = ""

    def label(self) -> str:
        parts = [self.mode, self.serial]
        if self.state != "ok":
            parts.append(self.state)
        if self.detail:
            parts.append(self.detail)
        return " ".join(parts)


def _run(argv, timeout: float = 20.0):
    try:
        return subprocess.run(
            [str(item) for item in argv],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=timeout,
        )
    except (FileNotFoundError, subprocess.TimeoutExpired, OSError):
        return None


def parse_adb_devices(text: str) -> list[Device]:
    """Parse ``adb devices -l`` output, keeping unavailable states for diagnostics."""
    devices: list[Device] = []
    for raw in text.splitlines():
        line = raw.strip()
        if not line or line.startswith("List of devices") or line.startswith("* "):
            continue
        parts = line.split()
        if len(parts) < 2:
            continue
        serial, state = parts[0], parts[1]
        detail = " ".join(parts[2:])
        if state == "device":
            devices.append(Device(serial, "adb", "ok", detail))
        elif state == "bootloader":
            devices.append(Device(serial, "fastboot", "ok", detail))
        else:
            devices.append(Device(serial, "adb", state, detail))
    return devices


def parse_fastboot_devices(text: str) -> list[Device]:
    devices: list[Device] = []
    for raw in text.splitlines():
        parts = raw.split()
        if len(parts) >= 2 and parts[1] == "fastboot":
            devices.append(Device(parts[0], "fastboot"))
    return devices


def parse_ioreg_usb(text: str) -> list[Device]:
    """Parse ``ioreg -r -c IOUSBHostDevice -l -w 0`` output for 05c6:9008."""
    devices: list[Device] = []
    for block in re.split(r"(?m)^(?=(?:\+-o|\|-o) )", text):
        vendor = re.search(r'"idVendor"\s*=\s*(\d+)', block)
        product = re.search(r'"idProduct"\s*=\s*(\d+)', block)
        if not vendor or not product:
            continue
        if int(vendor.group(1)) != EDL_VENDOR or int(product.group(1)) != EDL_PRODUCT:
            continue
        serial = re.search(
            r'"(?:USB Serial Number|kUSBSerialNumberString)"\s*=\s*"([^"]*)"', block
        )
        head = re.match(r"(?:\+-o|\|-o)\s+(\S+)", block)
        devices.append(
            Device(
                serial.group(1) if serial and serial.group(1) else "9008",
                "edl",
                "ok",
                head.group(1) if head else "",
            )
        )
    return devices


def parse_sysfs_usb(root: str | Path = "/sys/bus/usb/devices") -> list[Device]:
    """Scan Linux sysfs for Qualcomm 9008 (05c6:9008) USB devices."""
    base = Path(root)
    devices: list[Device] = []
    if not base.is_dir():
        return devices
    for entry in sorted(base.iterdir()):
        try:
            vendor = (entry / "idVendor").read_text().strip().lower()
            product = (entry / "idProduct").read_text().strip().lower()
        except OSError:
            continue
        if vendor != EDL_VENDOR_HEX or product != EDL_PRODUCT_HEX:
            continue
        try:
            serial = (entry / "serial").read_text().strip()
        except OSError:
            serial = ""
        devices.append(Device(serial or entry.name, "edl", "ok", entry.name))
    return devices


def parse_windows_ports(text: str) -> list[Device]:
    return [Device(port, "edl", "ok", "COM") for port in re.findall(r"\bCOM\d+\b", text)]


def detect_adb(executable: str = "adb") -> list[Device]:
    result = _run([executable, "devices", "-l"])
    if result is None or result.returncode != 0:
        return []
    return parse_adb_devices(result.stdout)


def detect_fastboot(executable: str = "fastboot") -> list[Device]:
    result = _run([executable, "devices"])
    if result is None or result.returncode != 0:
        return []
    return parse_fastboot_devices(result.stdout)


def _detect_windows_edl() -> list[Device]:
    shell = shutil.which("powershell") or shutil.which("pwsh")
    if not shell:
        return []
    query = (
        "$ErrorActionPreference='Stop'; "
        "Get-PnpDevice -Class Ports -PresentOnly | Where-Object { "
        "$_.InstanceId -match 'VID_05C6&PID_9008' -and $_.Status -eq 'OK' } | "
        "ForEach-Object { if ($_.FriendlyName -match '\\((COM[0-9]+)\\)') { $Matches[1] } }"
    )
    result = _run([shell, "-NoProfile", "-NonInteractive", "-Command", query], timeout=30)
    if result is None or result.returncode != 0:
        return []
    return parse_windows_ports(result.stdout)


def detect_edl() -> list[Device]:
    """Detect Qualcomm 9008 devices on macOS, Linux or Windows."""
    if sys.platform == "darwin":
        for cls in ("IOUSBHostDevice", "IOUSBDevice"):
            result = _run(["ioreg", "-r", "-c", cls, "-l", "-w", "0"])
            if result and result.returncode == 0 and result.stdout:
                found = parse_ioreg_usb(result.stdout)
                if found:
                    return found
        return []
    if sys.platform.startswith("linux"):
        return parse_sysfs_usb()
    if os.name == "nt":
        return _detect_windows_edl()
    return []


def detect_all(adb: str = "adb", fastboot: str = "fastboot") -> list[Device]:
    return [*detect_adb(adb), *detect_fastboot(fastboot), *detect_edl()]


def _pool(devices: list[Device], mode: str) -> list[Device]:
    if mode == "edl":
        return [device for device in devices if device.mode == "edl"]
    return [device for device in devices if device.mode == mode and device.state == "ok"]


def select(devices: list[Device], via: str = "auto", serial: str | None = None) -> Device:
    """Pick exactly one usable device; ``via`` is auto, adb, fastboot or edl."""
    if via not in ("auto", "adb", "fastboot", "edl"):
        raise DeviceError("unknown connection mode: " + str(via))
    modes = ("adb", "fastboot", "edl") if via == "auto" else (via,)
    for mode in modes:
        pool = _pool(devices, mode)
        if serial is not None:
            pool = [device for device in pool if device.serial == serial]
        if not pool:
            continue
        if len(pool) > 1:
            raise DeviceError(
                f"multiple {mode} devices connected; pass --serial ("
                + ", ".join(device.serial for device in pool)
                + ")"
            )
        return pool[0]
    if serial is not None:
        matching = [device for device in devices if device.serial == serial]
        if matching:
            raise DeviceError(
                "device "
                + serial
                + " is not usable: "
                + ", ".join(device.label() for device in matching)
            )
        raise DeviceError("no connected device with serial " + serial)
    if devices:
        raise DeviceError(
            "no usable device; connected: " + ", ".join(device.label() for device in devices)
        )
    raise DeviceError("no ADB, Fastboot or 9008 device connected")


def enter_edl(
    fastboot: str = "fastboot",
    serial: str | None = None,
    timeout: float = 60.0,
    poll: float = 0.5,
    log=None,
) -> list[Device]:
    """Move a Fastboot device into Qualcomm 9008 (EDL) and wait for enumeration."""
    base = [fastboot] + (["-s", serial] if serial else [])
    errors: list[str] = []
    for command in (["oem", "edl"], ["reboot", "edl"]):
        argv = [*base, *command]
        if log:
            log("$ " + " ".join(argv))
        result = _run(argv, timeout=30)
        if result is None:
            raise DeviceError(f"fastboot executable not found or timed out: {fastboot}")
        if result.returncode == 0:
            break
        errors.append(" ".join(command) + ": " + (result.stderr or result.stdout).strip())
    else:
        raise DeviceError("fastboot could not enter 9008/EDL: " + "; ".join(errors))
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        found = detect_edl()
        if found:
            if serial is None:
                return found
            matching = [device for device in found if device.serial == serial]
            if matching:
                return matching
            if len(found) == 1:
                return found
        time.sleep(poll)
    raise DeviceError(f"device did not enumerate as Qualcomm 9008 within {timeout:.0f}s")
