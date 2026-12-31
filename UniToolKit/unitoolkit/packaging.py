# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Rights-Reserved: TDM reserved under EU 2019/790 Art. 4(3), subject to LICENSE
"""Build local OTA and from-zero ("full") packages from a TurnipMetal candidate."""
from __future__ import annotations

from dataclasses import dataclass, field
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import stat
import struct
import subprocess
import sys
from xml.parsers.expat import ExpatError
import zipfile

from . import DEFAULT_PACKAGE_VERSION, __version__
from . import sensorpack


class PackageError(RuntimeError):
    """Raised when candidate inputs or package outputs are invalid."""


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def _timestamp() -> str:
    return datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def validate_boot(data: bytes) -> tuple[int, int, int, int]:
    """Validate the DarwinBoot header and the four section lengths."""
    if len(data) < 1040:
        raise PackageError("BOOT.BIN 过短")
    kernel, tree, ramdisk, trust = struct.unpack_from("<4I", data, 0)
    if not (kernel and tree and ramdisk and trust):
        raise PackageError("BOOT.BIN 头部四段长度无效")
    if 1040 + kernel + tree + ramdisk + trust != len(data):
        raise PackageError("BOOT.BIN 长度与头部四段长度之和不符")
    return kernel, tree, ramdisk, trust


def _boot_version(data: bytes) -> str:
    """Read the identity pair used by y700_peripherals/y700_release.py and y700_ota/Bundle.swift."""
    kernel, tree, _, _ = validate_boot(data)
    end = 1040 + kernel
    dt = data[end:end + tree]
    key = b"system-firmware-version".ljust(32, b"\0")
    pos = dt.find(key) + len(key)
    if dt.count(key) != 1 or pos + 4 > len(dt):
        raise PackageError("BOOT.BIN 缺少唯一的系统版本属性")
    size, = struct.unpack_from("<I", dt, pos)
    value = dt[pos + 4:pos + 4 + size]
    match = re.fullmatch(
        rb"Y700-macOS TB322FC I v(0\.14\.9|0\.15\.0|0\.17\.[01]) \(([0-9a-f]{12}|local-source)\)\0", value
    )
    if not match or len(value) != size:
        raise PackageError("BOOT.BIN 的 TB322FC I 版本或修订号无效")
    version = match[1].decode("ascii")
    marker = b"<key>_PrelinkInfoDictionary</key>"
    if data.count(marker, 1040, end) != 1:
        raise PackageError("BOOT.BIN 缺少唯一的 KC 驱动清单")
    try:
        anchor = data.index(marker, 1040, end)
        start = data.rindex(b"<plist", 1040, anchor)
        stop = data.index(b"</plist>", anchor, end) + len(b"</plist>")
        if stop - start >= 8 << 20:
            raise PackageError("KC 驱动清单过大")
        rows = plistlib.loads(data[start:stop])["_PrelinkInfoDictionary"]
        prefix = "org.erhai.driver."
        local = [row for row in rows if row["CFBundleIdentifier"].startswith(prefix)]
        ids = {row["CFBundleIdentifier"] for row in local}
        if len(local) != 30 or len(ids) != len(local):
            raise PackageError("KC 本地驱动缺失或重复")
        for row in local:
            if not (row["CFBundleVersion"] == row["CFBundleShortVersionString"]
                    == row.get("OSBundleCompatibleVersion", version) == version):
                raise PackageError("KC 本地驱动与设备树版本不一致")
        for row in rows:
            for name, required in row.get("OSBundleLibraries", {}).items():
                if not name.startswith(prefix):
                    continue
                if name not in ids:
                    raise PackageError(f"KC 本地依赖未解析: {name}")
                if required != version:
                    raise PackageError(f"KC 本地依赖与设备树版本不一致: {name}")
    except (ValueError, TypeError, KeyError, AttributeError, ExpatError, plistlib.InvalidFileException) as error:
        raise PackageError("KC 驱动清单无效") from error
    return version


def validate_sensor_pack(pack: bytes) -> dict[str, bytes]:
    try:
        files = sensorpack.unpack(pack)
    except sensorpack.SensorPackError as error:
        raise PackageError(f"erhai-sensors.pack 无效: {error}") from error
    for name in (
        "/vendor/etc/sensors/sns_reg_config",
        "/vendor/etc/sensors/config/json.lst",
        "/sys/devices/soc0/soc_id",
    ):
        if name not in files:
            raise PackageError("erhai-sensors.pack 缺少 " + name)
    if files["/sys/devices/soc0/soc_id"].strip() != sensorpack.SUPPORTED_SOC_ID.encode():
        raise PackageError("erhai-sensors.pack 的 soc_id 不是 TB322FC (618)")
    return files


@dataclass(frozen=True)
class Candidate:
    root: Path
    boot: bytes
    sensors: bytes
    boot_args: str | None
    version: str = field(init=False)

    def __post_init__(self):
        object.__setattr__(self, "version", _boot_version(self.boot))

    def package_version(self, requested: str | None) -> str:
        if requested is None:
            requested = DEFAULT_PACKAGE_VERSION
        if not re.fullmatch(r"v?" + re.escape(self.version) + r"(?:-test)?", requested):
            raise PackageError(f"预期版本 {requested!r} 与 BOOT.BIN 的 {self.version} 不一致，"
                               "历史候选须显式指定匹配的 --version")
        return requested

    @property
    def boot_sha256(self) -> str:
        return sha256(self.boot)

    @property
    def sensors_sha256(self) -> str:
        return sha256(self.sensors)


def _parse_sha256sums(text: str) -> dict[str, str]:
    entries: dict[str, str] = {}
    for line in text.splitlines():
        line = line.strip()
        if not line:
            continue
        digest, separator, name = line.partition("  ")
        name = name.strip()
        if not separator or not re.fullmatch(r"[0-9a-fA-F]{64}", digest) or not name or name in entries:
            raise PackageError("SHA256SUMS 格式无效: " + line[:80])
        entries[name] = digest.lower()
    return entries


def load_candidate(
    root: str | os.PathLike,
    sensors_override: str | os.PathLike | None = None,
) -> Candidate:
    """Load BOOT.BIN and erhai-sensors.pack from a candidate directory."""
    root = Path(root)
    boot_path = root / "EFI/DARWIN/BOOT.BIN"
    original = root / "EFI/DARWIN/erhai-sensors.pack"
    sensors_path = original if sensors_override is None else Path(sensors_override)
    if sensors_override is not None and sensors_path.is_dir():
        sensors_path = sensors_path / "erhai-sensors.pack"
    if not boot_path.is_file():
        raise PackageError("缺少 EFI/DARWIN/BOOT.BIN: " + str(root))
    if not sensors_path.is_file():
        raise PackageError("缺少 EFI/DARWIN/erhai-sensors.pack: " + str(sensors_path))
    boot = boot_path.read_bytes()
    pack = sensors_path.read_bytes()
    args_path = root / "boot-args.txt"
    boot_args = args_path.read_text().strip() if args_path.is_file() else None
    candidate = Candidate(root=root, boot=boot, sensors=pack, boot_args=boot_args)
    validate_sensor_pack(pack)
    sums_path = root / "SHA256SUMS"
    if not sums_path.is_file() or sums_path.is_symlink():
        raise PackageError("候选缺少普通文件 SHA256SUMS")
    recorded = _parse_sha256sums(sums_path.read_text(encoding="utf-8"))
    if recorded.get("EFI/DARWIN/BOOT.BIN") != candidate.boot_sha256:
        raise PackageError("BOOT.BIN 与 SHA256SUMS 不一致")
    if sensors_override is None or (original.exists() and original.samefile(sensors_path)):
        if recorded.get("EFI/DARWIN/erhai-sensors.pack") != candidate.sensors_sha256:
            raise PackageError("erhai-sensors.pack 与 SHA256SUMS 不一致")
    return candidate


def sha256sums(files: dict[str, bytes]) -> bytes:
    return "".join(
        f"{sha256(data)}  {name}\n" for name, data in sorted(files.items())
    ).encode()


def _write_zip(destination: Path, files: dict[str, tuple[bytes, int]]) -> None:
    if destination.exists() or destination.is_symlink():
        raise PackageError("输出文件已存在: " + str(destination))
    destination.parent.mkdir(parents=True, exist_ok=True)
    owned = None
    try:
        with zipfile.ZipFile(destination, "x", zipfile.ZIP_DEFLATED) as archive:
            owned = os.fstat(archive.fp.fileno())
            for name in sorted(files):
                data, mode = files[name]
                info = zipfile.ZipInfo(name, date_time=(1980, 1, 1, 0, 0, 0))
                info.compress_type = zipfile.ZIP_DEFLATED
                # The archive carries POSIX regular-file modes on every host.
                # ZipInfo otherwise labels them as DOS attributes on Windows.
                info.create_system = 3
                info.external_attr = (stat.S_IFREG | mode) << 16
                archive.writestr(info, data)
        with zipfile.ZipFile(destination) as archive:
            if archive.testzip() is not None:
                raise PackageError("zip 回读校验失败: " + str(destination))
            if sorted(archive.namelist()) != sorted(files):
                raise PackageError("zip 文件清单不一致: " + str(destination))
            for name, (data, mode) in files.items():
                if archive.read(name) != data or archive.getinfo(name).external_attr >> 16 != (stat.S_IFREG | mode):
                    raise PackageError("zip 回读不一致: " + name)
        if not os.path.samestat(destination.lstat(), owned):
            raise PackageError("zip 回读期间输出已被替换")
    except Exception:
        if owned is not None and destination.exists() and os.path.samestat(destination.lstat(), owned):
            destination.unlink(missing_ok=True)
        raise


def _ota_readme(version: str, label: str, has_tool: bool) -> bytes:
    tool_lines = (
        "- tools/y700-ota：机内更新工具（arm64 macOS，需管理员权限）\n"
        if has_tool
        else "- 未附带 tools/y700-ota\n"
    )
    text = f"""# TB322FC · {label} OTA 候选材料

- 版本：{version}
- 生成：UniToolKit {__version__}
- 内容：EFI/DARWIN/BOOT.BIN、EFI/DARWIN/erhai-sensors.pack、可选 boot-args.txt
{tool_lines}
**仅供本机使用。** 包内含 Apple 与第三方组件以及本机传感器参数，请勿上传、转发或用于其他设备。

## 主机校验

```sh
shasum -a 256 -c SHA256SUMS
```

打包只做 KC/DT 版本与输入预检和归档回读。请另用可信构建记录核对 BOOT.BIN 摘要。
未验证完整镜像、实机启动、机内更新或回退。请勿根据本包或随附工具直接执行更新。
Project 内的 App 和签名仍须由仓库的 APFS 回读流程验收。
详见仓库 `y700_ota/README.md` 与 `y700_powerkit/README.md`。
"""
    return text.encode()


def _full_readme(version: str, label: str, has_inputs: bool, inputs_name: str | None) -> bytes:
    inputs_line = (
        f"- stock-install/：原厂首装输入归档（{inputs_name}），内容见随附清单\n"
        if has_inputs
        else "- 未提供 stock-install/ 首装输入归档\n"
    )
    text = f"""# TB322FC · {label} 从0刷全量包（首装材料）

- 版本：{version}
- 生成：UniToolKit {__version__}
- 内容：EFI/DARWIN/BOOT.BIN、EFI/DARWIN/erhai-sensors.pack、可选 boot-args.txt
{inputs_line}
**仅供本机使用。** 包内含 Apple 与第三方组件、本机传感器参数，可能还含原厂固件与分区镜像，请勿上传或转发。

## 适用条件

仅适用于国行 TB322FC（SM8750）。归档只做主机输入预检和回读，未验证完整镜像或实机首装。
验收要求见仓库 `y700_build/README.md`。
原厂首装会重新分区并清空数据，**必须先完成备份并确认设备已解锁、底包与分区表匹配**。
仓库文档明确说明：首装输入归档不能直接交给 9008 工具盲目刷入，仍需完成独立引导试启动、
每机身份初始化与回读验收；本包不构成可直接刷机的通用 9008 安装包。

## 校验

```sh
shasum -a 256 -c SHA256SUMS
```

`stock-install/manifest.json` 记录首装输入归档的文件摘要与容量矩阵；
`manifest.json` 记录本包的文件清单、版本与来源。
"""
    return text.encode()


def build_ota(
    candidate: Candidate,
    out_path: str | os.PathLike,
    *,
    version: str,
    label: str | None = None,
    ota_tool: str | os.PathLike | None = None,
    ota_license: str | os.PathLike | None = None,
) -> dict:
    """Write an OTA update package zip and return its manifest."""
    version = candidate.package_version(version)
    destination = Path(out_path)
    label = label or "TurnipMetal 03"
    files: dict[str, tuple[bytes, int]] = {}
    payload: dict[str, bytes] = {}

    def add(name: str, data: bytes, mode: int = 0o644) -> None:
        files[name] = (data, mode)
        payload[name] = data

    add("EFI/DARWIN/BOOT.BIN", candidate.boot)
    add("EFI/DARWIN/erhai-sensors.pack", candidate.sensors)
    if candidate.boot_args is not None:
        add("boot-args.txt", (candidate.boot_args + "\n").encode())
    tool_record = None
    if ota_tool is not None:
        tool_path = Path(ota_tool)
        if not tool_path.is_file():
            raise PackageError("y700-ota 工具不存在: " + str(tool_path))
        tool_data = tool_path.read_bytes()
        add("tools/y700-ota", tool_data, 0o755)
        tool_record = {"path": "tools/y700-ota", "sha256": sha256(tool_data), "bytes": len(tool_data)}
        license_path = Path(ota_license) if ota_license else tool_path.with_name("y700-ota-LICENSE.txt")
        if license_path.is_file():
            add("tools/y700-ota-LICENSE.txt", license_path.read_bytes())
    add("README.md", _ota_readme(version, label, ota_tool is not None))
    add("SHA256SUMS", sha256sums(payload))
    manifest = {
        "toolkit": "UniToolKit",
        "toolkit_version": __version__,
        "kind": "ota",
        "version": version,
        "label": label,
        "created_at": _timestamp(),
        "boot": {"path": "EFI/DARWIN/BOOT.BIN", "sha256": candidate.boot_sha256, "bytes": len(candidate.boot)},
        "sensors": {
            "path": "EFI/DARWIN/erhai-sensors.pack",
            "sha256": candidate.sensors_sha256,
            "bytes": len(candidate.sensors),
        },
        "boot_args": candidate.boot_args,
        "ota_tool": tool_record,
        "files": {
            name: {"sha256": sha256(data), "bytes": len(data)} for name, data in sorted(payload.items())
        },
    }
    files["manifest.json"] = (json.dumps(manifest, indent=2, sort_keys=True).encode() + b"\n", 0o644)
    _write_zip(destination, files)
    return manifest


def _unique_fields(pairs):
    record = dict(pairs)
    if len(record) != len(pairs):
        raise PackageError("首装输入归档 manifest 含重复字段")
    return record


def load_inputs_archive(path: str | os.PathLike) -> tuple[dict[str, bytes], dict]:
    """Load and verify a ``y700_build/full.py pack`` stock-install inputs archive."""
    path = Path(path)
    files: dict[str, bytes] = {}
    seen = set()

    def check_name(name):
        parts = name.split("/")
        if (name.casefold() in seen or not name.isprintable() or "\\" in name or ":" in name
                or any(not part or part.endswith((" ", ".")) for part in parts)):
            raise PackageError("首装输入归档路径无效或重复: " + name)
        seen.add(name.casefold())

    if path.is_symlink():
        raise PackageError("首装输入归档不能是符号链接")
    if path.is_dir():
        for item in sorted(path.rglob("*")):
            if item.is_symlink() or not (item.is_dir() or item.is_file()):
                raise PackageError("首装输入不是普通文件: " + str(item))
            if item.is_file():
                name = item.relative_to(path).as_posix()
                check_name(name)
                files[name] = item.read_bytes()
    elif path.is_file():
        with zipfile.ZipFile(path) as archive:
            for entry in archive.infolist():
                name = entry.filename
                check_name(name)
                if entry.orig_filename != name or stat.S_IFMT(entry.external_attr >> 16) not in (0, stat.S_IFREG):
                    raise PackageError("首装输入不是普通文件: " + name)
                files[name] = archive.read(entry)
    else:
        raise PackageError("首装输入归档不存在: " + str(path))
    if "manifest.json" not in files:
        raise PackageError("首装输入归档缺少 manifest.json")
    try:
        manifest = json.loads(files["manifest.json"], object_pairs_hook=_unique_fields)
    except ValueError as error:
        raise PackageError("首装输入归档 manifest.json 无效") from error
    if not isinstance(manifest, dict) or manifest.get("kind") != "stock-install-inputs":
        raise PackageError("首装输入归档的 manifest kind 不是 stock-install-inputs")
    if (manifest.get("model") != "TB322FC" or manifest.get("directly_flashable") is not False
            or manifest.get("requires_unlocked_bl") is not True or manifest.get("device_writes") is not False):
        raise PackageError("首装输入归档机型或操作限制不一致")
    recorded = manifest.get("sha256")
    if not isinstance(recorded, dict) or "shared/EFI/DARWIN/BOOT.BIN" not in recorded:
        raise PackageError("首装输入归档 manifest 缺少 sha256 清单")
    for name, digest in recorded.items():
        if name not in files:
            raise PackageError("首装输入归档缺少文件: " + name)
        if sha256(files[name]) != digest:
            raise PackageError("首装输入归档文件摘要不符: " + name)
    extra = set(files) - set(recorded) - {"manifest.json"}
    if extra:
        raise PackageError("首装输入归档包含清单外文件: " + ", ".join(sorted(extra)[:5]))
    return files, manifest


def build_full(
    candidate: Candidate,
    out_path: str | os.PathLike,
    *,
    version: str,
    label: str | None = None,
    inputs: str | os.PathLike | None = None,
) -> dict:
    """Write a from-zero ("full") package zip and return its manifest."""
    version = candidate.package_version(version)
    if inputs is None:
        raise PackageError(
            "full 包需要 --inputs（y700_build/full.py pack 生成的首装输入归档），"
            "或在仓库检出中提供 --gpt/--disk/--stock/--board 让 UniToolKit 调用 full.py 生成"
        )
    input_files, input_manifest = load_inputs_archive(inputs)
    if _boot_version(input_files["shared/EFI/DARWIN/BOOT.BIN"]) != candidate.version:
        raise PackageError("首装输入的 BOOT.BIN 与候选版本不一致")
    destination = Path(out_path)
    label = label or "TurnipMetal 03"
    files: dict[str, tuple[bytes, int]] = {}
    payload: dict[str, bytes] = {}

    def add(name: str, data: bytes, mode: int = 0o644) -> None:
        files[name] = (data, mode)
        payload[name] = data

    add("EFI/DARWIN/BOOT.BIN", candidate.boot)
    add("EFI/DARWIN/erhai-sensors.pack", candidate.sensors)
    if candidate.boot_args is not None:
        add("boot-args.txt", (candidate.boot_args + "\n").encode())
    for name in sorted(input_files):
        add("stock-install/" + name, input_files[name])
    add("README.md", _full_readme(version, label, True, Path(inputs).name))
    add("SHA256SUMS", sha256sums(payload))
    manifest = {
        "toolkit": "UniToolKit",
        "toolkit_version": __version__,
        "kind": "full-from-zero",
        "version": version,
        "label": label,
        "created_at": _timestamp(),
        "directly_flashable": bool(input_manifest.get("directly_flashable", False)),
        "boot": {"path": "EFI/DARWIN/BOOT.BIN", "sha256": candidate.boot_sha256, "bytes": len(candidate.boot)},
        "sensors": {
            "path": "EFI/DARWIN/erhai-sensors.pack",
            "sha256": candidate.sensors_sha256,
            "bytes": len(candidate.sensors),
        },
        "boot_args": candidate.boot_args,
        "stock_install": {
            "archive": Path(inputs).name,
            "kind": input_manifest.get("kind"),
            "model": input_manifest.get("model"),
            "requires_unlocked_bl": input_manifest.get("requires_unlocked_bl"),
            "directly_flashable": input_manifest.get("directly_flashable", False),
            "system_logical_bytes": input_manifest.get("system_logical_bytes"),
            "files": len(input_files),
        },
        "files": {
            name: {"sha256": sha256(data), "bytes": len(data)} for name, data in sorted(payload.items())
        },
    }
    files["manifest.json"] = (json.dumps(manifest, indent=2, sort_keys=True).encode() + b"\n", 0o644)
    _write_zip(destination, files)
    return manifest


def generate_inputs_archive(
    repo_root: str | os.PathLike,
    *,
    gpt: list[str | os.PathLike] | None = None,
    disk: str | os.PathLike | None = None,
    stock: str | os.PathLike | None = None,
    board: str | os.PathLike | None = None,
    output: str | os.PathLike,
    log=print,
) -> Path:
    """Run ``y700_build/full.py pack`` in a repository checkout."""
    repo_root = Path(repo_root).absolute()
    script = repo_root / "y700_build/full.py"
    if not script.is_file():
        raise PackageError("仓库检出中缺少 y700_build/full.py: " + str(repo_root))
    output = Path(output).absolute()
    argv = [sys.executable, "-B", str(script), "pack", "--output", str(output)]
    for item in gpt or []:
        argv += ["--gpt", str(Path(item).absolute())]
    if disk:
        argv += ["--disk", str(Path(disk).absolute())]
    if stock:
        argv += ["--stock", str(Path(stock).absolute())]
    if board:
        argv += ["--board", str(Path(board).absolute())]
    log("$ " + " ".join(argv))
    result = subprocess.run(argv, cwd=repo_root, capture_output=True, text=True)
    if result.returncode != 0:
        detail = (result.stderr or result.stdout).strip()[-600:]
        raise PackageError(f"y700_build/full.py pack 失败 (exit {result.returncode}): {detail}")
    if not output.is_file():
        raise PackageError("y700_build/full.py pack 未生成 " + str(output))
    return output
