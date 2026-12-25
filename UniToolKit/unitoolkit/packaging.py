# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Rights-Reserved: TDM reserved under EU 2019/790 Art. 4(3), subject to LICENSE
"""Build local OTA and from-zero ("full") packages from a TurnipMetal candidate."""
from __future__ import annotations

from dataclasses import dataclass
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import stat
import struct
import subprocess
import sys
import zipfile

from . import __version__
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
        if not separator or len(digest) != 64:
            raise PackageError("SHA256SUMS 格式无效: " + line[:80])
        entries[name.strip()] = digest.lower()
    return entries


def load_candidate(
    root: str | os.PathLike,
    sensors_override: str | os.PathLike | None = None,
) -> Candidate:
    """Load BOOT.BIN and erhai-sensors.pack from a candidate directory."""
    root = Path(root)
    boot_path = root / "EFI/DARWIN/BOOT.BIN"
    sensors_path = root / "EFI/DARWIN/erhai-sensors.pack"
    override_path: Path | None = None
    if sensors_override is not None:
        override_path = Path(sensors_override)
        if override_path.is_dir():
            override_path = override_path / "erhai-sensors.pack"
        sensors_path = override_path
    if not boot_path.is_file():
        raise PackageError("缺少 EFI/DARWIN/BOOT.BIN: " + str(root))
    if not sensors_path.is_file():
        raise PackageError("缺少 EFI/DARWIN/erhai-sensors.pack: " + str(sensors_path))
    boot = boot_path.read_bytes()
    validate_boot(boot)
    pack = sensors_path.read_bytes()
    validate_sensor_pack(pack)
    sums_path = root / "SHA256SUMS"
    if sums_path.is_file():
        recorded = _parse_sha256sums(sums_path.read_text())
        if "EFI/DARWIN/BOOT.BIN" in recorded:
            if recorded["EFI/DARWIN/BOOT.BIN"] != sha256(boot):
                raise PackageError("BOOT.BIN 与 SHA256SUMS 不一致")
        if override_path is None and "EFI/DARWIN/erhai-sensors.pack" in recorded:
            if recorded["EFI/DARWIN/erhai-sensors.pack"] != sha256(pack):
                raise PackageError("erhai-sensors.pack 与 SHA256SUMS 不一致")
    boot_args = None
    args_path = root / "boot-args.txt"
    if args_path.is_file():
        boot_args = args_path.read_text().strip()
    return Candidate(root=root, boot=boot, sensors=pack, boot_args=boot_args)


def sha256sums(files: dict[str, bytes]) -> bytes:
    return "".join(
        f"{sha256(data)}  {name}\n" for name, data in sorted(files.items())
    ).encode()


def _write_zip(destination: Path, files: dict[str, tuple[bytes, int]]) -> None:
    if destination.exists():
        raise PackageError("输出文件已存在: " + str(destination))
    destination.parent.mkdir(parents=True, exist_ok=True)
    try:
        with zipfile.ZipFile(destination, "x", zipfile.ZIP_DEFLATED) as archive:
            for name in sorted(files):
                data, mode = files[name]
                info = zipfile.ZipInfo(name, date_time=(1980, 1, 1, 0, 0, 0))
                info.compress_type = zipfile.ZIP_DEFLATED
                info.external_attr = (stat.S_IFREG | mode) << 16
                archive.writestr(info, data)
        with zipfile.ZipFile(destination) as archive:
            if archive.testzip() is not None:
                raise PackageError("zip 回读校验失败: " + str(destination))
            if sorted(archive.namelist()) != sorted(files):
                raise PackageError("zip 文件清单不一致: " + str(destination))
            for name, (data, _) in files.items():
                if archive.read(name) != data:
                    raise PackageError("zip 回读不一致: " + name)
    except Exception:
        destination.unlink(missing_ok=True)
        raise


def _ota_readme(version: str, label: str, has_tool: bool) -> bytes:
    tool_lines = (
        "- tools/y700-ota：机内更新工具（arm64 macOS，需管理员权限）\n"
        if has_tool
        else "- 未附带 tools/y700-ota；请使用目标机已有的更新工具或从仓库构建\n"
    )
    text = f"""# TB322FC · {label} OTA 更新包

- 版本：{version}
- 生成：UniToolKit {__version__}
- 内容：EFI/DARWIN/BOOT.BIN、EFI/DARWIN/erhai-sensors.pack、boot-args.txt
{tool_lines}
**仅供本机使用。** 包内含 Apple 与第三方组件以及本机传感器参数，请勿上传、转发或用于其他设备。
本包只更新启动卷里的 EFI/DARWIN/BOOT.BIN（工具会保留 BOOT.PREV.BIN 回退副本），不会重新分区、清空数据或改写系统盘。

## 校验

```sh
shasum -a 256 -c SHA256SUMS
```

## 更新与回退

目标机须已安装带本地 ESP 写入接口的启动包（PowerKit 02 及以上），并能读取有效电量。

```sh
sudo tools/y700-ota status
sudo tools/y700-ota verify EFI/DARWIN/BOOT.BIN --expected-sha256 <BOOT_SHA256>
sudo tools/y700-ota apply EFI/DARWIN/BOOT.BIN --expected-sha256 <BOOT_SHA256>
sudo tools/y700-ota rollback --expected-sha256 <PREV_SHA256>
```

`<BOOT_SHA256>` 取 `SHA256SUMS` 中 `EFI/DARWIN/BOOT.BIN` 的摘要。替换传感器参数需要另外写入
`EFI/DARWIN/erhai-sensors.pack`；本包不会自动改动机内已有的传感器文件。
详见仓库 `y700_ota/README.md` 与 `y700_powerkit/README.md`。
"""
    return text.encode()


def _full_readme(version: str, label: str, has_inputs: bool, inputs_name: str | None) -> bytes:
    inputs_line = (
        f"- stock-install/：原厂首装输入归档（{inputs_name}），含系统盘分片、分区表、独立引导与维护程序\n"
        if has_inputs
        else "- 未提供 stock-install/ 首装输入归档\n"
    )
    text = f"""# TB322FC · {label} 从0刷全量包（首装材料）

- 版本：{version}
- 生成：UniToolKit {__version__}
- 内容：EFI/DARWIN/BOOT.BIN、EFI/DARWIN/erhai-sensors.pack、boot-args.txt
{inputs_line}
**仅供本机使用。** 包内含 Apple 与第三方组件、本机传感器参数，可能还含原厂固件与分区镜像，请勿上传或转发。

## 适用条件

仅适用于国行 TB322FC（SM8750），按仓库 `y700_build/README.md` 的原厂首装检查流程使用。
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


def load_inputs_archive(path: str | os.PathLike) -> tuple[dict[str, bytes], dict]:
    """Load and verify a ``y700_build/full.py pack`` stock-install inputs archive."""
    path = Path(path)
    files: dict[str, bytes] = {}
    if path.is_dir():
        for item in sorted(path.rglob("*")):
            if item.is_file():
                files[item.relative_to(path).as_posix()] = item.read_bytes()
    elif path.is_file():
        with zipfile.ZipFile(path) as archive:
            for name in archive.namelist():
                if name.endswith("/"):
                    continue
                files[name] = archive.read(name)
    else:
        raise PackageError("首装输入归档不存在: " + str(path))
    if "manifest.json" not in files:
        raise PackageError("首装输入归档缺少 manifest.json")
    try:
        manifest = json.loads(files["manifest.json"])
    except ValueError as error:
        raise PackageError("首装输入归档 manifest.json 无效") from error
    if manifest.get("kind") != "stock-install-inputs":
        raise PackageError("首装输入归档的 manifest kind 不是 stock-install-inputs")
    recorded = manifest.get("sha256")
    if not isinstance(recorded, dict) or not recorded:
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
    if inputs is None:
        raise PackageError(
            "full 包需要 --inputs（y700_build/full.py pack 生成的首装输入归档），"
            "或在仓库检出中提供 --gpt/--disk/--stock/--board 让 UniToolKit 调用 full.py 生成"
        )
    input_files, input_manifest = load_inputs_archive(inputs)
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
    repo_root = Path(repo_root)
    script = repo_root / "y700_build/full.py"
    if not script.is_file():
        raise PackageError("仓库检出中缺少 y700_build/full.py: " + str(repo_root))
    output = Path(output)
    argv = [sys.executable, "-B", str(script), "pack", "--output", str(output)]
    for item in gpt or []:
        argv += ["--gpt", str(item)]
    if disk:
        argv += ["--disk", str(disk)]
    if stock:
        argv += ["--stock", str(stock)]
    if board:
        argv += ["--board", str(board)]
    log("$ " + " ".join(argv))
    result = subprocess.run(argv, cwd=repo_root, capture_output=True, text=True)
    if result.returncode != 0:
        detail = (result.stderr or result.stdout).strip()[-600:]
        raise PackageError(f"y700_build/full.py pack 失败 (exit {result.returncode}): {detail}")
    if not output.is_file():
        raise PackageError("y700_build/full.py pack 未生成 " + str(output))
    return output
