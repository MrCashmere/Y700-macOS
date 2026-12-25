# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Rights-Reserved: TDM reserved under EU 2019/790 Art. 4(3), subject to LICENSE
"""Acquire TB322FC sensor parameters from a connected device and build erhai-sensors.pack."""
from __future__ import annotations

from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile
import re

from . import __version__
from . import devices
from . import edl as edl_module
from .sensorpack import (
    REGISTRY_PREFIX,
    SOC_ATTRS,
    SUPPORTED_SOC_ID,
    TB322FC_SOC,
    VENDOR_PREFIX,
    SensorPackError,
    build_pack,
    registry_from_persist,
    unpack,
)


class SensorError(RuntimeError):
    """Raised when sensor parameters cannot be read or validated."""


KNOWN_PROGRAMMERS = {
    "8cc88ed5aab39bd7301205eeef07692625e9d8a72f449c43b477885861e968d6":
        "TB322FC ZUXOS 1.1.11.120 xbl_s_devprg_ns.melf",
}


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def _timestamp() -> str:
    return datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def usable_serial(serial: str | None) -> str | None:
    """Drop placeholder serials that qdl cannot match (missing USB serial, COM ports)."""
    if not serial or serial == "9008" or re.fullmatch(r"COM\d+", serial):
        return None
    return serial


class Adb:
    """Small adb wrapper that reads device files through ``exec-out`` (binary safe)."""

    def __init__(self, executable: str = "adb", serial: str | None = None):
        self.executable = executable
        self.serial = serial
        self._root: str | bool | None = None

    def _base(self) -> list[str]:
        return [self.executable] + (["-s", self.serial] if self.serial else [])

    def _run(self, args: list[str], timeout: float = 120.0, binary: bool = False):
        try:
            return subprocess.run(
                self._base() + args,
                capture_output=True,
                text=not binary,
                encoding="utf-8" if not binary else None,
                errors="replace" if not binary else None,
                timeout=timeout,
            )
        except FileNotFoundError as error:
            raise SensorError(f"adb executable not found: {self.executable}") from error
        except subprocess.TimeoutExpired as error:
            raise SensorError(f"adb command timed out: {' '.join(args)}") from error

    def shell(self, command: str, timeout: float = 120.0) -> tuple[int, str, str]:
        result = self._run(["shell", command], timeout=timeout)
        return result.returncode, result.stdout or "", result.stderr or ""

    def exec_out(self, command: str, timeout: float = 300.0) -> bytes:
        result = self._run(["exec-out", command], timeout=timeout, binary=True)
        if result.returncode != 0:
            error = result.stderr
            if isinstance(error, bytes):
                error = error.decode(errors="replace")
            raise SensorError(
                f"adb exec-out failed ({result.returncode}): {(error or '').strip()[-300:]}"
            )
        return result.stdout

    def getprop(self, name: str) -> str:
        code, out, _ = self.shell(f"getprop {shlex.quote(name)}", timeout=30)
        return out.strip() if code == 0 else ""

    def root_prefix(self) -> str | bool:
        """Return "" for a root shell, a su prefix, or False when root is unavailable."""
        if self._root is not None:
            return self._root
        code, out, _ = self.shell("id -u", timeout=30)
        if code == 0 and out.strip() == "0":
            self._root = ""
            return self._root
        for prefix in ("su -c", "su 0 sh -c"):
            code, out, _ = self.shell(f"{prefix} {shlex.quote('id -u')}", timeout=30)
            if code == 0 and out.strip() == "0":
                self._root = prefix
                return self._root
        self._root = False
        return self._root

    def root_command(self, command: str) -> str | None:
        prefix = self.root_prefix()
        if prefix is False:
            return None
        if prefix == "":
            return command
        return f"{prefix} {shlex.quote(command)}"

    def list_files(self, remote_dir: str, root: bool = False) -> list[str]:
        command = f"find {shlex.quote(remote_dir)} -type f"
        if root:
            rooted = self.root_command(command)
            if rooted is None:
                raise SensorError(
                    f"设备未提供 root/su，无法读取 {remote_dir}；"
                    "请在已 root 的 Android 上运行，或使用 Fastboot -> 9008 方式"
                )
            command = rooted
        code, out, err = self.shell(command, timeout=120)
        if code != 0:
            raise SensorError(
                f"adb find {remote_dir} failed: {(err or out).strip()[-300:]}"
            )
        prefix = remote_dir.rstrip("/") + "/"
        return sorted(
            line.strip() for line in out.splitlines() if line.strip().startswith(prefix)
        )

    def read_file(self, remote_path: str, root: bool = False, timeout: float = 300.0) -> bytes:
        command = f"cat {shlex.quote(remote_path)}"
        if root:
            rooted = self.root_command(command)
            if rooted is None:
                raise SensorError(
                    f"设备未提供 root/su，无法读取 {remote_path}；"
                    "请在已 root 的 Android 上运行，或使用 Fastboot -> 9008 方式"
                )
            command = rooted
        return self.exec_out(command, timeout=timeout)

    def read_tree(self, remote_dir: str, root: bool = False) -> dict[str, bytes]:
        prefix = remote_dir.rstrip("/") + "/"
        files: dict[str, bytes] = {}
        for path in self.list_files(remote_dir, root=root):
            files[path[len(prefix):]] = self.read_file(path, root=root)
        if not files:
            raise SensorError("设备目录为空或不存在: " + remote_dir)
        return files


def find_sevenz(explicit: str | None = None) -> str | None:
    for candidate in (
        explicit,
        os.environ.get("UNITOOLKIT_7ZZ"),
        shutil.which("7zz"),
        shutil.which("7z"),
    ):
        if candidate:
            return str(candidate)
    here = Path(__file__).resolve()
    for parent in here.parents:
        candidate = parent / "bin/7zz"
        if candidate.is_file():
            return str(candidate)
    return None


def load_vendor_dir(path: str | os.PathLike) -> dict[str, bytes]:
    """Load ``vendor/etc/sensors`` (or its parent) as relative-path -> bytes."""
    path = Path(path)
    root = None
    for candidate in (
        path,
        path / "etc/sensors",
        path / "vendor/etc/sensors",
        path / "sensors",
    ):
        if (candidate / "sns_reg_config").is_file() and (candidate / "config").is_dir():
            root = candidate
            break
    if root is None:
        raise SensorError(
            f"找不到 vendor 传感器配置（需要 sns_reg_config 与 config/）: {path}"
        )
    files: dict[str, bytes] = {}
    for item in sorted(root.rglob("*")):
        if item.is_symlink():
            raise SensorError("vendor 传感器配置包含符号链接: " + str(item))
        if item.is_file():
            files[item.relative_to(root).as_posix()] = item.read_bytes()
    if "config/json.lst" not in files:
        raise SensorError("vendor 传感器配置缺少 config/json.lst")
    return files


def extract_vendor_image(
    image: str | os.PathLike,
    destination: str | os.PathLike,
    sevenz: str | None = None,
    log=print,
) -> dict[str, bytes]:
    """Extract ``etc/sensors`` from a vendor.img / super image and load it."""
    tool = find_sevenz(sevenz)
    if tool is None:
        raise SensorError(
            "需要 7zz/7z 解包 vendor 镜像；请安装 7-Zip、传入 --sevenz 或直接使用 --vendor 目录"
        )
    image = Path(image)
    if not image.is_file():
        raise SensorError("vendor 镜像不存在: " + str(image))
    destination = Path(destination)
    destination.mkdir(parents=True, exist_ok=True)
    log(f"extract vendor sensor config from {image.name}")
    result = subprocess.run(
        [
            tool,
            "x",
            "-y",
            str(image),
            "etc/sensors/config",
            "etc/sensors/sns_reg_config",
        ],
        cwd=destination,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    if result.returncode != 0:
        raise SensorError(
            "7z 解包 vendor 镜像失败: " + (result.stderr or result.stdout).strip()[-300:]
        )
    return load_vendor_dir(destination / "etc/sensors")


def _write_bundle(
    out_dir: str | os.PathLike,
    vendor: dict[str, bytes],
    registry: dict[str, bytes],
    soc0: dict[str, str],
    extra: dict,
) -> dict:
    destination = Path(out_dir)
    if destination.exists():
        if not destination.is_dir() or any(destination.iterdir()):
            raise SensorError(f"输出目录必须是新目录或空目录: {destination}")
    try:
        blob = build_pack(vendor, registry, soc0)
    except SensorPackError as error:
        raise SensorError(str(error)) from error
    entries = len(unpack(blob))
    destination.mkdir(parents=True, exist_ok=True, mode=0o700)
    files: dict[str, dict] = {}

    def put(relative: str, data: bytes) -> None:
        path = destination / relative
        path.parent.mkdir(parents=True, exist_ok=True, mode=0o700)
        path.write_bytes(data)
        os.chmod(path, 0o600)
        files[relative] = {"sha256": sha256(data), "bytes": len(data)}

    for name, body in sorted(vendor.items()):
        put("vendor/etc/sensors/" + name, body)
    for name, body in sorted(registry.items()):
        put("persist/sensors/registry/" + name, body)
    for name in SOC_ATTRS:
        put("soc0/" + name, soc0[name].strip().encode() + b"\n")
    put("erhai-sensors.pack", blob)
    manifest = {
        "toolkit": "UniToolKit",
        "toolkit_version": __version__,
        "kind": "sensor-parameters",
        "captured_at": _timestamp(),
        **extra,
        "files": files,
        "pack": {
            "path": "erhai-sensors.pack",
            "sha256": sha256(blob),
            "bytes": len(blob),
            "entries": entries,
        },
    }
    manifest_path = destination / "manifest.json"
    manifest_path.write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n")
    os.chmod(manifest_path, 0o600)
    return manifest


def acquire_adb(
    serial: str | None,
    out_dir: str | os.PathLike,
    *,
    adb: str = "adb",
    log=print,
) -> dict:
    """Read vendor config, persist registry and soc0 from an ADB-connected Android."""
    transport = Adb(adb, serial)
    device = {
        "serial": serial or "",
        "model": transport.getprop("ro.product.model"),
        "device": transport.getprop("ro.product.device"),
        "build": transport.getprop("ro.build.display.id"),
        "android": transport.getprop("ro.build.version.release"),
        "platform": transport.getprop("ro.board.platform"),
    }
    soc0: dict[str, str] = {}
    for name in SOC_ATTRS:
        code, out, err = transport.shell(f"cat /sys/devices/soc0/{name}", timeout=30)
        value = out.strip()
        if code != 0 or not value:
            raise SensorError(
                f"无法读取 /sys/devices/soc0/{name}: {(err or out).strip()[-200:]}"
            )
        soc0[name] = value
    if soc0["soc_id"] != SUPPORTED_SOC_ID:
        raise SensorError(
            f"不支持的 SoC id {soc0['soc_id']!r}；UniToolKit 目标为 TB322FC / SM8750 (soc_id 618)"
        )
    log("adb: read vendor sensor config")
    vendor = transport.read_tree(VENDOR_PREFIX)
    log("adb: read persist sensor registry")
    registry = transport.read_tree(REGISTRY_PREFIX, root=True)
    manifest = _write_bundle(
        out_dir,
        vendor,
        registry,
        soc0,
        {
            "acquired_via": "adb",
            "device": device,
            "soc0_source": "device",
            "vendor_source": "device",
            "registry_source": "adb",
        },
    )
    return manifest


def resolve_programmer(explicit: str | os.PathLike | None = None) -> Path:
    candidates: list[Path] = []
    if explicit:
        candidates.append(Path(explicit))
    env = os.environ.get("UNITOOLKIT_FIREHOSE")
    if env:
        candidates.append(Path(env))
    roots = [Path.cwd(), *Path(__file__).resolve().parents]
    for root in roots:
        candidates += [
            root / "stock/images/xbl_s_devprg_ns.melf",
            root / "Tools/prog_firehose_tb322fc.melf",
        ]
    for candidate in candidates:
        if candidate.is_file():
            return candidate
    raise SensorError(
        "未找到 9008 Firehose 维护程序（prog_firehose_*.melf）；"
        "请用 --programmer 指定，或设置 UNITOOLKIT_FIREHOSE"
    )


def describe_programmer(path: Path, log=print) -> str:
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    label = KNOWN_PROGRAMMERS.get(digest)
    if label:
        log(f"programmer: {path.name} ({label})")
    else:
        log(f"WARNING programmer {path.name} is not a known TB322FC stock image: {digest}")
    return digest


def acquire_edl(
    out_dir: str | os.PathLike,
    *,
    programmer: str | os.PathLike,
    vendor: str | os.PathLike | None = None,
    vendor_image: str | os.PathLike | None = None,
    sevenz: str | None = None,
    qdl: str | None = None,
    serial: str | None = None,
    keep_persist: bool = False,
    reset: bool = False,
    timeout: float = 600.0,
    from_fastboot: bool = False,
    fastboot: str = "fastboot",
    log=print,
) -> dict:
    """Read the persist registry over 9008 (optionally entering EDL from Fastboot)."""
    if vendor is None and vendor_image is None:
        raise SensorError(
            "9008 模式只能读取 persist 分区；请通过 --vendor 或 --vendor-image "
            "提供本机 vendor/etc/sensors 配置"
        )
    destination = Path(out_dir)
    if destination.exists():
        if not destination.is_dir() or any(destination.iterdir()):
            raise SensorError(f"输出目录必须是新目录或空目录: {destination}")
    with tempfile.TemporaryDirectory() as temporary:
        persist_path = Path(temporary) / "persist.img"
        if vendor is not None:
            vendor_files = load_vendor_dir(vendor)
            vendor_source = "directory"
        else:
            vendor_files = extract_vendor_image(vendor_image, temporary, sevenz, log)
            vendor_source = "image"
        acquired = "edl"
        edl_serial = usable_serial(serial)
        if from_fastboot:
            found = devices.enter_edl(fastboot, serial, timeout=60.0, log=log)
            if found:
                edl_serial = usable_serial(found[0].serial) or usable_serial(serial)
            acquired = "fastboot-edl"
            log(f"device entered 9008: {edl_serial or 'unknown serial'}")
        try:
            edl_module.read_persist(
                persist_path,
                programmer=programmer,
                qdl=qdl,
                serial=edl_serial,
                timeout=timeout,
                log=log,
            )
            if reset:
                edl_module.reset_device(
                    qdl=qdl, programmer=programmer, serial=edl_serial, log=log
                )
        except edl_module.EdlError as error:
            raise SensorError(str(error)) from error
        data = persist_path.read_bytes()
    try:
        registry = registry_from_persist(data)
    except SensorPackError as error:
        raise SensorError("无法解析 persist 镜像: " + str(error)) from error
    soc0 = dict(TB322FC_SOC)
    manifest = _write_bundle(
        destination,
        vendor_files,
        registry,
        soc0,
        {
            "acquired_via": acquired,
            "device": {"serial": edl_serial or "", "model": "TB322FC", "soc_id": soc0["soc_id"]},
            "soc0_source": "known-tb322fc",
            "vendor_source": vendor_source,
            "registry_source": "persist-ext4",
            "persist_sha256": sha256(data),
        },
    )
    if keep_persist:
        persist_path = destination / "persist.img"
        persist_path.write_bytes(data)
        os.chmod(persist_path, 0o600)
        manifest["persist_image"] = {
            "path": "persist.img",
            "sha256": sha256(data),
            "bytes": len(data),
        }
        manifest["files"]["persist.img"] = {
            "sha256": sha256(data),
            "bytes": len(data),
        }
        (destination / "manifest.json").write_text(
            json.dumps(manifest, indent=2, sort_keys=True) + "\n"
        )
    return manifest


def acquire(
    out_dir: str | os.PathLike,
    *,
    via: str = "auto",
    serial: str | None = None,
    adb: str = "adb",
    fastboot: str = "fastboot",
    programmer: str | os.PathLike | None = None,
    qdl: str | None = None,
    vendor: str | os.PathLike | None = None,
    vendor_image: str | os.PathLike | None = None,
    sevenz: str | None = None,
    keep_persist: bool = False,
    reset: bool = False,
    timeout: float = 600.0,
    log=print,
) -> dict:
    """Dispatch to ADB or 9008 acquisition based on the connected device."""
    if via == "auto":
        try:
            device = devices.select(devices.detect_all(adb, fastboot), "auto", serial)
        except devices.DeviceError as error:
            raise SensorError(str(error)) from error
        via = device.mode
        serial = usable_serial(device.serial)
    elif serial is None:
        try:
            device = devices.select(devices.detect_all(adb, fastboot), via, None)
        except devices.DeviceError as error:
            raise SensorError(str(error)) from error
        serial = usable_serial(device.serial)
    if via == "adb":
        return acquire_adb(serial, out_dir, adb=adb, log=log)
    if via not in ("fastboot", "edl"):
        raise SensorError("unknown connection mode: " + str(via))
    programmer_path = resolve_programmer(programmer)
    describe_programmer(programmer_path, log)
    return acquire_edl(
        out_dir,
        programmer=programmer_path,
        vendor=vendor,
        vendor_image=vendor_image,
        sevenz=sevenz,
        qdl=qdl,
        serial=serial,
        keep_persist=keep_persist,
        reset=reset,
        timeout=timeout,
        from_fastboot=(via == "fastboot"),
        fastboot=fastboot,
        log=log,
    )
