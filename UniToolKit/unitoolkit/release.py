# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Rights-Reserved: TDM reserved under EU 2019/790 Art. 4(3), subject to LICENSE
"""Build the self-contained UniToolKit source release archive."""
from __future__ import annotations

from pathlib import Path
import re

from . import __version__
from .packaging import _write_zip, sha256, sha256sums


class ReleaseError(RuntimeError):
    """Raised when the release archive cannot be built."""


def sanitize_version(version: str) -> str:
    cleaned = re.sub(r"[^A-Za-z0-9._+-]+", "-", version.strip()).strip("-")
    return cleaned or "dev"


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
可在 Windows / macOS / Linux 本机运行，无需 GitHub 或网络。

### 功能

- `unitoolkit detect`：列出已连接的 ADB、Fastboot 与 Qualcomm 9008（EDL）设备。
- `unitoolkit sensors`：自动获取已连接设备的传感器参数并生成 `erhai-sensors.pack`。
  - ADB：读取 `/vendor/etc/sensors`、`/mnt/vendor/persist/sensors/registry` 与 `/sys/devices/soc0`。
  - Fastboot：自动 `fastboot oem edl` 进入 9008，通过 `qdl` 读取 `persist` 分区并解析 ext4 注册表。
- `unitoolkit pack ota`：从 TurnipMetal 候选目录生成 OTA 更新包（BOOT.BIN、传感器包、`y700-ota`）。
- `unitoolkit pack full`：生成从0刷全量包（首装材料：候选启动文件 + `y700_build/full.py` 首装输入归档）。
- `unitoolkit pack all`：一次生成 OTA 与全量包。
- `unitoolkit release`：生成本发布归档。

### 快速开始

```sh
unzip {archive}
cd UniToolKit
python3 -B -m unitoolkit --version
python3 -B -m unitoolkit --help
```

版本号只标识工具。打包已有候选时，按其实际系统版本设置 `--version`。打包不会更新 BOOT.BIN 内的版本或驱动。

需要 Python 3.11+（仅标准库）。ADB 路径需要 `adb`；Fastboot -> 9008 路径需要 `fastboot`、`qdl`（v2.9+）
与本地原厂 Firehose 维护程序；解析 `vendor.img` 还需要 7-Zip。详见包内 `README.md`。

### 校验

```sh
shasum -a 256 -c SHA256SUMS     # macOS
sha256sum -c SHA256SUMS         # Linux
```

Windows PowerShell：`Get-FileHash UniToolKit-*.zip -Algorithm SHA256`，与 `.zip.sha256` 比对。
"""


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
    # An extracted source release carries its own licence and NOTICE. Do not
    # pick up a different repository merely because it contains the extraction.
    root = Path(repo_root) if repo_root else (
        toolkit_dir if (toolkit_dir / "LICENSES/LicenseRef-MITNC-1.1.txt").is_file() else find_repo_root()
    )
    if root is None or not all((root / name).is_file() for name in ("LICENSES/LicenseRef-MITNC-1.1.txt", "NOTICE")):
        raise ReleaseError("缺少 UniToolKit 许可或 NOTICE，无法生成发布归档")
    clean_version = sanitize_version(version or __version__)
    destination = Path(out_dir)
    if destination.exists() and (not destination.is_dir() or any(destination.iterdir())):
        raise ReleaseError(f"输出目录必须是新目录或空目录: {destination}")
    destination.mkdir(parents=True, exist_ok=True)
    payload: dict[str, tuple[bytes, int]] = {}
    package = toolkit_dir / "unitoolkit"
    for source in sorted(package.glob("*.py")):
        payload[f"UniToolKit/unitoolkit/{source.name}"] = (source.read_bytes(), 0o644)
    for name in ("README.md", "test_unitoolkit.py"):
        source = toolkit_dir / name
        if not source.is_file():
            raise ReleaseError("缺少发布文件: " + str(source))
        payload[f"UniToolKit/{name}"] = (source.read_bytes(), 0o644)
    payload["UniToolKit/VERSION"] = (clean_version.encode() + b"\n", 0o644)
    for name in ("LICENSES/LicenseRef-MITNC-1.1.txt", "NOTICE"):
        payload[f"UniToolKit/{name}"] = ((root / name).read_bytes(), 0o644)
    inner_sums = sha256sums(
        {name[len("UniToolKit/"):]: data for name, (data, _) in payload.items()}
    )
    payload["UniToolKit/SHA256SUMS"] = (inner_sums, 0o644)
    root_sums = sha256sums({name: data for name, (data, _) in payload.items()})
    payload["SHA256SUMS"] = (root_sums, 0o644)
    archive_name = f"UniToolKit-{clean_version}.zip"
    archive_path = destination / archive_name
    _write_zip(archive_path, payload)
    digest = sha256(archive_path.read_bytes())
    checksum_name = archive_name + ".sha256"
    (destination / checksum_name).write_text(f"{digest}  {archive_name}\n")
    (destination / "SHA256SUMS").write_text(
        f"{digest}  {archive_name}\n"
        f"{sha256((destination / checksum_name).read_bytes())}  {checksum_name}\n"
    )
    (destination / "RELEASE_NOTES.md").write_text(
        _release_notes(clean_version, tag, digest, archive_name)
    )
    if log:
        log(f"PASS {archive_path.name} {digest}")
    return {
        "archive": str(archive_path),
        "sha256": digest,
        "version": clean_version,
        "files": sorted(payload),
    }
