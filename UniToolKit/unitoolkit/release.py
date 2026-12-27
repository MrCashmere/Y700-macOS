# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Rights-Reserved: TDM reserved under EU 2019/790 Art. 4(3), subject to LICENSE
"""Build the self-contained UniToolKit source release archive."""
from __future__ import annotations

import hashlib
from pathlib import Path
import re
import stat
import zipfile
import zlib

from . import __version__
from .packaging import _write_zip, sha256, sha256sums


_MODULES = ("__init__", "__main__", "cli", "devices", "edl", "packaging", "release", "sensorpack", "sensors")
_SOURCES = ("README.md", "test_unitoolkit.py", "VERSION", *(f"unitoolkit/{name}.py" for name in _MODULES))
_NOTICES = ("LICENSES/LicenseRef-MITNC-1.1.txt", "NOTICE")


class ReleaseError(RuntimeError):
    """Raised when a source archive cannot be built or verified."""


def find_repo_root() -> Path | None:
    here = Path(__file__).resolve()
    for parent in here.parents:
        if (parent / "LICENSES/LicenseRef-MITNC-1.1.txt").is_file() and (
            parent / "VERSION"
        ).is_file():
            return parent
    return None


def _release_notes(version: str, tag: str | None, digest: str, archive: str) -> str:
    tag_line = f"- 标签：`{tag}`\n" if tag else ""
    return f"""## UniToolKit {version}

{tag_line}- 归档文件：`{archive}`
- SHA-256：`{digest}`

UniToolKit 是 TB322FC（Lenovo Legion Y700 Gen 4，SM8750）的本地工具箱，仅包含源码与脚本，
**不包含** Apple 系统镜像、联想/高通固件、本机传感器参数或构建产物。
新增代码按 MIT + No Capture License (MITNC-1.1) 提供，全文见包内
`LICENSES/LicenseRef-MITNC-1.1.txt`；引用的既有生成器保持原许可。
工具支持本地离线运行。本版仅在 macOS 进行主机测试和源码 ZIP 验证。

### 本次修复

同标签的 Y700 源码修复了部分 TB322FC 在启动时切换内屏刷新率导致 WindowServer 退出的问题。
本 ZIP 只包含工具。要使用显示修复，需从仓库的 v{version} 源码重新构建 TM03。
下载或重新打包工具不会更改设备上的驱动。v0.17.0 和 v0.17.1 均只支持离线核验，未开放机内 OTA 写入。

### 功能

- `unitoolkit detect`：列出已连接的 ADB、Fastboot 与 Qualcomm 9008（EDL）设备。
- `unitoolkit sensors`：自动获取已连接设备的传感器参数并生成 `erhai-sensors.pack`。
  - ADB：读取 `/vendor/etc/sensors`、`/mnt/vendor/persist/sensors/registry` 与 `/sys/devices/soc0`。
  - Fastboot：自动 `fastboot oem edl` 进入 9008，通过 `qdl` 读取 `persist` 分区并解析 ext4 注册表。
- `unitoolkit pack ota`：从候选目录归档 BOOT.BIN、传感器包和可选的 `y700-ota`。
- `unitoolkit pack full`：生成从0刷全量包（首装材料：候选启动文件 + `y700_build/full.py` 首装输入归档）。
- `unitoolkit pack all`：一次生成 OTA 与全量包。
- `unitoolkit verify-candidate`：只读执行 KC/DT 版本与输入预检，未验证完整镜像。
- `unitoolkit release`：生成本发布归档。
- `unitoolkit verify-release`：使用独立取得的 SHA-256 离线核对工具 ZIP 和清单。

### 快速开始

先核对下方的摘要和清单。已有可信工具副本时，在其目录中运行
`python3 -B -m unitoolkit verify-release {archive} --expected-sha256 "$EXPECTED_SHA256"`。
请从可信发布记录独立取得预期摘要，并将归档和两个外部校验文件放在同一目录。

```sh
unzip {archive}
cd UniToolKit
python3 -B -m unitoolkit --version
python3 -B -m unitoolkit --help
```

工具版本为 {version}。`pack ota`、`pack full` 和 `pack all` 默认要求候选同版。
历史候选须显式传入匹配的 `--version 0.17.0`、`--version 0.15.0` 或 `--version 0.14.9`。打包不会修改 BOOT.BIN。
本版只完成主机验证。实机启动、更新、回退与首装均待验收，请勿依据预检结果直接安装。

要复验这四个文件，请从相同提交的仓库根目录运行
`python3 -B y700_ci/test_toolkit_archive.py ../release-unitoolkit/{version}`，按实际交付目录调整路径并使用打包时的环境。
若发布说明列有标签，还需加上 `--tag` 和原标签。单独解压 ZIP 运行测试会缺少两份仓库参考程序。
完整复验会提供这两份参考程序并拒绝任何测试跳过。

需要 Python 3.11+（仅标准库）。ADB 路径需要 `adb`；Fastboot -> 9008 路径需要 `fastboot`、`qdl`（v2.9+）
与本地原厂 Firehose 维护程序；解析 `vendor.img` 还需要 7-Zip。详见包内 `README.md`。

### 校验

```sh
shasum -a 256 -c SHA256SUMS     # macOS
sha256sum -c SHA256SUMS         # Linux
```

Windows PowerShell：`Get-FileHash UniToolKit-*.zip -Algorithm SHA256`，与 `.zip.sha256` 比对。
"""


def _add_checksums(payload: dict[str, bytes]) -> None:
    payload["UniToolKit/SHA256SUMS"] = sha256sums(
        {name.removeprefix("UniToolKit/"): data for name, data in payload.items()}
    )
    payload["SHA256SUMS"] = sha256sums(payload)


def verify_release(archive: str | Path, expected_sha256: str, version: str = __version__) -> None:
    """Check a download against an independent digest without extracting or executing it."""
    path = Path(archive)
    if version not in (__version__, "0.17.0", "0.15.0", "v0.15.0") or path.name != f"UniToolKit-{version}.zip":
        raise ReleaseError("归档名称与指定的工具版本不一致")
    if not re.fullmatch(r"[0-9a-fA-F]{64}", expected_sha256):
        raise ReleaseError("需要独立提供的 64 位十六进制 SHA-256")
    side = path.with_name(path.name + ".sha256")
    sums = path.with_name("SHA256SUMS")
    if any(p.is_symlink() or not p.is_file() for p in (path, side, sums)):
        raise ReleaseError("归档与两个校验文件必须是普通文件")
    with path.open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
        if digest != expected_sha256.lower():
            raise ReleaseError("归档与预期 SHA-256 不一致")
        line = f"{digest}  {path.name}\n"
        if side.read_text(encoding="ascii") != line or sums.read_text(encoding="ascii") != (
            line + f"{sha256(side.read_bytes())}  {side.name}\n"
        ):
            raise ReleaseError("外部 SHA256SUMS 或 .sha256 不一致")
        stream.seek(0)
        names = {"UniToolKit/" + name for name in (*_SOURCES, *_NOTICES)}
        expected = names | {"SHA256SUMS", "UniToolKit/SHA256SUMS"}
        try:
            with zipfile.ZipFile(stream) as z:
                if sorted(z.namelist()) != sorted(expected) or any(
                    entry.orig_filename != entry.filename or entry.external_attr >> 16 != (stat.S_IFREG | 0o644)
                    or entry.flag_bits & 1
                    for entry in z.infolist()
                ):
                    raise ReleaseError("归档成员或权限不一致")
                payload = {name: z.read(name) for name in names}
                if payload["UniToolKit/VERSION"] != (version + "\n").encode() or not all(payload.values()):
                    raise ReleaseError("归档版本不一致或含空文件")
                _add_checksums(payload)
                for name in expected - names:
                    if z.read(name) != payload[name]:
                        raise ReleaseError("归档内部校验失败: " + name)
        except (zipfile.BadZipFile, zlib.error, EOFError, NotImplementedError) as error:
            raise ReleaseError("损坏或不支持的 ZIP") from error


def build_release(
    out_dir: str | Path,
    version: str | None = None,
    *,
    tag: str | None = None,
    repo_root: str | Path | None = None,
    log=print,
) -> dict:
    """Write ``UniToolKit-<version>.zip`` plus checksum files and release notes."""
    toolkit_dir = Path(__file__).resolve().parents[1]
    # An extracted release must use its own notices and verified source bytes.
    extracted = any((toolkit_dir / name).exists() for name in ("SHA256SUMS", *_NOTICES))
    root = toolkit_dir if extracted else toolkit_dir.parent
    if repo_root is not None and not root.samefile(repo_root):
        raise ReleaseError("许可和 NOTICE 必须来自当前源码目录")
    for label in (version, tag):
        if label is not None and label not in (__version__, "v" + __version__):
            raise ReleaseError("版本或标签与 UniToolKit/VERSION 不一致")
    if (root / "VERSION").read_text(encoding="ascii").strip() != __version__:
        raise ReleaseError("仓库与 UniToolKit 版本不一致")
    destination = Path(out_dir)
    if destination.exists() and (not destination.is_dir() or any(destination.iterdir())):
        raise ReleaseError(f"输出目录必须是新目录或空目录: {destination}")
    payload = {}
    for name in (*_SOURCES, *_NOTICES):
        base = root if name in _NOTICES else toolkit_dir
        source = base / name
        if source.is_symlink() or source.parent.is_symlink() or not source.is_file():
            raise ReleaseError("缺少发布文件或路径为符号链接: " + str(source))
        payload["UniToolKit/" + name] = source.read_bytes()
    if not all(payload.values()):
        raise ReleaseError("源码、许可或 NOTICE 为空")
    if not extracted:
        if payload["UniToolKit/VERSION"].splitlines() != [__version__.encode()]:
            raise ReleaseError("工具版本文件不一致")
        payload["UniToolKit/VERSION"] = (__version__ + "\n").encode()
    _add_checksums(payload)
    if extracted:
        sums = toolkit_dir / "SHA256SUMS"
        if sums.is_symlink() or not sums.is_file() or sums.read_bytes() != payload["UniToolKit/SHA256SUMS"]:
            raise ReleaseError("解压源码与随附 SHA256SUMS 不符")
    archive_name = f"UniToolKit-{__version__}.zip"
    archive_path = destination / archive_name
    _write_zip(archive_path, {name: (data, 0o644) for name, data in payload.items()})
    archive_data = archive_path.read_bytes()
    digest = sha256(archive_data)
    checksum_name = archive_name + ".sha256"
    checksum = f"{digest}  {archive_name}\n".encode()
    for name, data in (
        (checksum_name, checksum),
        ("SHA256SUMS", sha256sums({archive_name: archive_data, checksum_name: checksum})),
        ("RELEASE_NOTES.md", _release_notes(__version__, tag, digest, archive_name).encode()),
    ):
        with (destination / name).open("xb") as stream:
            stream.write(data)
    verify_release(archive_path, digest)
    if log:
        log(f"PASS {archive_path.name} {digest}")
    return {
        "archive": str(archive_path),
        "sha256": digest,
        "version": __version__,
        "files": sorted(payload),
    }
