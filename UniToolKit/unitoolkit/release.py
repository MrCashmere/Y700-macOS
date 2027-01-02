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

from . import DEFAULT_PACKAGE_VERSION, DEFAULT_SOURCE_GRAPHICS, PROJECT_SOURCE_VERSION, __version__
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

{tag_line}- 归档：{archive}
- SHA-256：{digest}

TB322FC（Lenovo Legion Y700 Gen 4 / SM8750）工具源码、测试、文档与许可独立发布。
支持只读候选状态、离线 ZIP/版本/双层摘要检查，以及现有输入匹配的本地归档。
工具 {version}；主线源码 {DEFAULT_SOURCE_GRAPHICS} {PROJECT_SOURCE_VERSION}；打包匹配保持 {DEFAULT_PACKAGE_VERSION} / TM03。
默认只读查询 TM130；保留 TM100、TM110、TM120 的显式历史查询。

### 只读使用

Python 3.11+，采用标准库。先从可信发布记录取得独立 SHA-256，
在可信工具副本里核对归档及同目录的 .zip.sha256 和 SHA256SUMS：

    python3 -B -m unitoolkit verify-release {archive} --expected-sha256 "$EXPECTED_SHA256"

解压后进入 UniToolKit 目录：

    python3 -B -m unitoolkit --version
    python3 -B -m unitoolkit candidate-status --version {PROJECT_SOURCE_VERSION} --json

Windows PowerShell 可使用 py -3 与 Get-FileHash -Algorithm SHA256。
候选状态只报告源码/版本匹配。归档只含工具源码，
不包含 Apple 系统镜像、联想/高通固件、本机传感器参数或构建产物。

### 验收与安全条件

从同提交完整仓库运行：

    python3 -B UniToolKit/test_unitoolkit.py
    python3 -B y700_ci/test_toolkit_archive.py ../release-unitoolkit/{version}

指定标签构建时，复验也传相同 --tag。完整归档复验比对两份仓库参考实现、版本、
文件内容、目录清单、四份发布文件及独立重打包的字节；历史工具归档使用其对应版本。
实机操作属于独立的原厂授权、机型/输入匹配、完整备份及确认流程；全量安装清空数据。
工具打包入口继续要求原版本匹配，并保留摘要核对及保护。详见包内 README.md 与 NOTICE。
独立新增代码沿用 MITNC-1.1，既有引用实现沿用原许可。
"""


def _add_checksums(payload: dict[str, bytes]) -> None:
    payload["UniToolKit/SHA256SUMS"] = sha256sums(
        {name.removeprefix("UniToolKit/"): data for name, data in payload.items()}
    )
    payload["SHA256SUMS"] = sha256sums(payload)


def verify_release(archive: str | Path, expected_sha256: str, version: str = __version__) -> None:
    """Check a download against an independent digest without extracting or executing it."""
    path = Path(archive)
    if version not in (__version__, "1.2.0", "0.17.1", "0.17.0", "0.15.0", "v0.15.0") or path.name != f"UniToolKit-{version}.zip":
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
    expected_root_version = __version__ if extracted else PROJECT_SOURCE_VERSION
    if (root / "VERSION").read_text(encoding="ascii").strip() != expected_root_version:
        raise ReleaseError("项目源码或独立工具的版本与其版本约定不一致")
    if not extracted and (root / "CANDIDATE_VERSION").read_text(encoding="ascii").strip() != DEFAULT_PACKAGE_VERSION:
        raise ReleaseError("仓库默认候选与工具默认候选不一致")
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
