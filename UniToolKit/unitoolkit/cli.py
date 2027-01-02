# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Rights-Reserved: TDM reserved under EU 2019/790 Art. 4(3), subject to LICENSE
"""Command line interface for UniToolKit."""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import re
from pathlib import Path
import sys
import tempfile
import zipfile
import zlib

from . import DEFAULT_PACKAGE_VERSION, DEFAULT_SOURCE_GRAPHICS, PROJECT_SOURCE_VERSION, __version__
from . import devices
from . import edl
from . import packaging
from . import release as release_module
from . import sensors


def _print_json(data) -> None:
    print(json.dumps(data, ensure_ascii=False, indent=2, sort_keys=True))


def cmd_detect(args) -> int:
    found = devices.detect_all(args.adb, args.fastboot)
    if args.json:
        _print_json(
            [
                {"serial": d.serial, "mode": d.mode, "state": d.state, "detail": d.detail}
                for d in found
            ]
        )
    elif not found:
        print("未检测到 ADB / Fastboot / 9008 设备。")
    else:
        for device in found:
            print(device.label())
    return 0 if found else 1


def cmd_sensors(args) -> int:
    manifest = sensors.acquire(
        args.out,
        via=args.via,
        serial=args.serial,
        adb=args.adb,
        fastboot=args.fastboot,
        programmer=args.programmer,
        qdl=args.qdl,
        vendor=args.vendor,
        vendor_image=args.vendor_image,
        sevenz=args.sevenz,
        keep_persist=args.keep_persist,
        reset=args.reset,
        timeout=args.timeout,
    )
    if args.json:
        _print_json(manifest)
    else:
        print(f"PASS 传感器参数已保存: {args.out}")
        print(
            f"     erhai-sensors.pack: {manifest['pack']['bytes']} bytes, "
            f"{manifest['pack']['entries']} entries"
        )
        print(f"     sha256: {manifest['pack']['sha256']}")
        print(f"     采集方式: {manifest['acquired_via']}")
    return 0


def _find_ota_tool(candidate: Path) -> Path | None:
    for option in (
        candidate / "tools/y700-ota",
        candidate.parent / "tools/y700-ota",
    ):
        if option.is_file():
            return option
    return None


def cmd_pack_ota(args) -> int:
    candidate = packaging.load_candidate(args.candidate, args.sensors)
    ota_tool = args.ota_tool
    if ota_tool is None:
        ota_tool = _find_ota_tool(Path(args.candidate))
    manifest = packaging.build_ota(
        candidate,
        args.out,
        version=args.pack_version,
        label=args.label,
        ota_tool=ota_tool,
        ota_license=args.ota_license,
    )
    if args.json:
        _print_json(manifest)
    else:
        print(f"PASS OTA 包: {args.out}")
        print(f"     BOOT.BIN: {manifest['boot']['sha256']}")
        print(f"     erhai-sensors.pack: {manifest['sensors']['sha256']}")
    return 0


def _find_default_inputs(candidate: Path) -> Path | None:
    roots = [candidate, candidate.parent, Path.cwd()]
    repo_root = release_module.find_repo_root()
    if repo_root is not None:
        roots += [repo_root, repo_root.parent]
    for root in roots:
        for name in ("TB322FC-stock-install-inputs.zip",):
            option = root / name
            if option.is_file():
                return option
    return None


def _build_full_inputs(args):
    if args.inputs is not None:
        return args.inputs, None
    default = _find_default_inputs(Path(args.candidate))
    if default is not None and not (args.gpt or args.disk or args.stock or args.board):
        return default, None
    if not (args.gpt or args.disk or args.stock or args.board):
        raise packaging.PackageError(
            "full 包需要 --inputs（或在候选目录、仓库根目录放置 TB322FC-stock-install-inputs.zip），"
            "或提供 --gpt/--disk/--stock/--board 让 UniToolKit 调用仓库 y700_build/full.py pack "
            "生成首装输入归档"
        )
    repo_root = Path(args.repo_root) if args.repo_root else release_module.find_repo_root()
    if repo_root is None:
        raise packaging.PackageError(
            "当前不在仓库检出中，找不到 y700_build/full.py；请直接传入 --inputs 归档"
        )
    holder = tempfile.TemporaryDirectory()
    output = Path(holder.name) / "TB322FC-stock-install-inputs.zip"
    packaging.generate_inputs_archive(
        repo_root,
        gpt=args.gpt,
        disk=args.disk,
        stock=args.stock,
        board=args.board,
        output=output,
    )
    return output, holder


def cmd_pack_full(args) -> int:
    candidate = packaging.load_candidate(args.candidate, args.sensors)
    version = candidate.package_version(args.pack_version)
    inputs, holder = _build_full_inputs(args)
    try:
        manifest = packaging.build_full(
            candidate,
            args.out,
            version=version,
            label=args.label,
            inputs=inputs,
        )
    finally:
        if holder is not None:
            holder.cleanup()
    if args.json:
        _print_json(manifest)
    else:
        print(f"PASS 从0刷全量包: {args.out}")
        print(f"     BOOT.BIN: {manifest['boot']['sha256']}")
        print(f"     erhai-sensors.pack: {manifest['sensors']['sha256']}")
        print(f"     stock-install: {manifest['stock_install']['files']} files")
    return 0


def cmd_pack_all(args) -> int:
    candidate = packaging.load_candidate(args.candidate, args.sensors)
    version = candidate.package_version(args.pack_version)
    out_dir = Path(args.out_dir)
    prefix = args.prefix or f"TB322FC-TurnipMetal-03-{version}"
    if not prefix.isprintable() or any(char in prefix for char in "/\\:"):
        raise packaging.PackageError("--prefix 必须是文件名前缀")
    ota_out = out_dir / f"{prefix}-OTA.zip"
    full_out = out_dir / f"{prefix}-full.zip"
    ota_tool = args.ota_tool
    if ota_tool is None:
        ota_tool = _find_ota_tool(Path(args.candidate))
    if ota_tool is not None and not ota_tool.is_file():
        raise packaging.PackageError("y700-ota 工具不存在: " + str(ota_tool))
    if any(p.exists() or p.is_symlink() for p in (ota_out, full_out)):
        raise packaging.PackageError("输出文件已存在")
    inputs, holder = _build_full_inputs(args)
    try:
        # Validate the shared BOOT before writing either output.
        full_manifest = packaging.build_full(
            candidate,
            full_out,
            version=version,
            label=args.label,
            inputs=inputs,
        )
        ota_manifest = packaging.build_ota(
            candidate,
            ota_out,
            version=version,
            label=args.label,
            ota_tool=ota_tool,
            ota_license=args.ota_license,
        )
    finally:
        if holder is not None:
            holder.cleanup()
    if args.json:
        _print_json({"ota": ota_manifest, "full": full_manifest})
    else:
        print(f"PASS OTA 包: {ota_out}")
        print(f"PASS 从0刷全量包: {full_out}")
    return 0


def cmd_release(args) -> int:
    result = release_module.build_release(
        args.out, args.version, tag=args.tag, repo_root=args.repo_root, log=None
    )
    if args.json:
        _print_json(result)
    else:
        print(f"PASS UniToolKit 发布归档: {result['archive']}")
        print(f"     sha256: {result['sha256']}")
    return 0


def cmd_verify_release(args) -> int:
    release_module.verify_release(args.archive, args.expected_sha256, args.version)
    print(f"PASS {args.archive.name} {args.expected_sha256.lower()}")
    return 0


def cmd_verify_candidate(args) -> int:
    candidate = packaging.load_candidate(args.candidate)
    candidate.package_version(args.version)
    digest = candidate.boot_sha256
    if digest != args.expected_sha256.lower():
        raise packaging.PackageError("BOOT.BIN 与预期 SHA-256 不一致")
    print(f"PASS KC/DT 版本与输入预检 {candidate.version}，未验证完整镜像或实机更新。BOOT.BIN SHA-256 {digest}")
    return 0


# This is a source-candidate report, not an extension of the package version set.
_DISPLAY_LANES = ("panel", "dp", "cursor", "color", "bands")
_SOURCE_REPORTS = {"1.0.0": _DISPLAY_LANES, "1.0.1": (*_DISPLAY_LANES, "blank-wake")}
# No post-TM100 generation accepts the TM100 report schema or install-package version.
_PARTIAL_GRAPHICS = {"1.1.0":"TM110", "1.2.0":"TM120", "1.3.0":"TM130"}
_FRAME_LANE = "panel-frame-personalities"


def _unique_json_fields(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError("显示报告包含重复字段: " + key)
        result[key] = value
    return result


def _display_report(path: Path, expected_sha256: str, source_version: str) -> dict:
    lanes = _SOURCE_REPORTS[source_version]
    if not re.fullmatch(r"[0-9a-fA-F]{64}", expected_sha256):
        raise ValueError("报告预期 SHA-256 必须是 64 位十六进制字符串")
    if not path.is_file():
        raise ValueError("显示报告文件不存在")
    with path.open("rb") as handle:
        raw = handle.read(65537)
    if len(raw) > 65536:
        raise ValueError("显示报告过大（限 64 KiB）")
    digest = hashlib.sha256(raw).hexdigest()
    if digest != expected_sha256.lower():
        raise ValueError("显示报告与预期 SHA-256 不一致")
    try:
        report = json.loads(raw.decode("utf-8"), object_pairs_hook=_unique_json_fields)
    except RecursionError as error:
        raise ValueError("显示报告嵌套层数过多") from error
    if not isinstance(report, dict) or set(report) != {*lanes, _FRAME_LANE}:
        raise ValueError("显示报告缺少或包含未知测试组")
    results = {}
    for lane in (*lanes, _FRAME_LANE):
        row = report[lane]
        if not isinstance(row, dict):
            raise ValueError("测试组不是对象: " + lane)
        if lane == _FRAME_LANE and row == {
            "status": "BLOCKED",
            "reason": "requires legitimate Apple SDK and framework runtime; no substitute",
        }:
            results[lane] = "BLOCKED"
            continue
        if (set(row) != {"status", "exit", "sanitizer_lines", "seconds"}
            or row["status"] != "PASS"
            or type(row["exit"]) is not int or row["exit"] != 0
            or type(row["sanitizer_lines"]) is not int or row["sanitizer_lines"] != 0
            or type(row["seconds"]) not in (int, float)
            or not 0 <= row["seconds"] <= sys.float_info.max
            or not math.isfinite(row["seconds"])):
            raise ValueError("未知、未通过或异常的显示测试组: " + lane)
        results[lane] = "PASS"
    return {"sha256": digest, "groups": results,
            "status": "HOST_PASS_WITH_BLOCKED" if "BLOCKED" in results.values() else "HOST_PASS"}


def cmd_candidate_status(args) -> int:
    tm100 = args.version in _SOURCE_REPORTS
    partial = args.version in _PARTIAL_GRAPHICS
    if (args.display_report is None) != (args.expected_sha256 is None):
        raise ValueError("--display-report 与 --expected-sha256 必须同时指定")
    if args.display_report is not None and not tm100:
        raise ValueError("--display-report 仅识别实验性 TM100 源码测试报告")
    data = {
        "toolkit_version": __version__, "selected_source_version": args.version,
        "default_source_version": PROJECT_SOURCE_VERSION, "default_source_graphics": DEFAULT_SOURCE_GRAPHICS,
        "selected_source_graphics": _PARTIAL_GRAPHICS[args.version] if partial else "TM100" if tm100 else "TurnipMetal 03",
        "default_package_version": DEFAULT_PACKAGE_VERSION, "default_package_graphics": "TurnipMetal 03",
        "default_graphics": "TurnipMetal 03",  # Compatibility alias for package graphics.
        "candidate_kind": ("partial-experimental-source" if partial else
                           "experimental-source" if tm100 else "default-package-preflight"),
        "display_report": None,
        "scope": ("source integration status only; not a validated system or installable package" if partial
                  else "local host display report structure and digest only"),
        "target_runtime_validated": False, "installation_validated": False,
    }
    if partial:
        data.update(integration_status="partial", installable_package=False,
                    accepts_display_report=False)
    if args.display_report is not None:
        data["display_report"] = _display_report(args.display_report, args.expected_sha256, args.version)
    if args.json:
        _print_json(data)
    else:
        print(f"UniToolKit {__version__}；默认源码版本 {PROJECT_SOURCE_VERSION} / {DEFAULT_SOURCE_GRAPHICS}")
        print(f"既有打包匹配版本 {DEFAULT_PACKAGE_VERSION} / TurnipMetal 03")
        if partial:
            print(f"{_PARTIAL_GRAPHICS[args.version]} {args.version} 实验性源码，仅部分适配；不是可安装包。")
        elif tm100:
            print(f"TM100 {args.version} 实验性独立源码候选")
        else:
            print(f"{args.version} 现有打包预检路径")
        if data["display_report"] is not None:
            report = data["display_report"]
            print(f"{report['status']} 仅显示报告结构与摘要核对: {report['sha256']}")
            for lane, status in report["groups"].items():
                print(f"  {lane}: {status}")
        else:
            print("未读取主机测试报告。")
        print("不验证目标运行、真机、完整镜像或安装；不改变打包匹配版本。")
    return 0


def cmd_version(_args) -> int:
    print(f"UniToolKit {__version__}")
    return 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="unitoolkit",
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument("--version", action="version", version=f"UniToolKit {__version__}")
    sub = parser.add_subparsers(dest="command", required=True)

    detect = sub.add_parser("detect", help="列出已连接的 ADB / Fastboot / 9008 设备")
    detect.add_argument("--adb", default="adb", help="adb 可执行文件（默认 adb）")
    detect.add_argument("--fastboot", default="fastboot", help="fastboot 可执行文件（默认 fastboot）")
    detect.add_argument("--json", action="store_true")
    detect.set_defaults(func=cmd_detect)

    sensor = sub.add_parser("sensors", help="自动获取已连接设备的传感器参数")
    sensor.add_argument("--out", type=Path, required=True, help="新的私有输出目录")
    sensor.add_argument("--via", choices=("auto", "adb", "fastboot", "edl"), default="auto")
    sensor.add_argument("--serial", help="指定设备序列号")
    sensor.add_argument("--adb", default="adb", help="adb 可执行文件")
    sensor.add_argument("--fastboot", default="fastboot", help="fastboot 可执行文件")
    sensor.add_argument("--programmer", type=Path, help="9008 Firehose 维护程序（.melf/.elf）")
    sensor.add_argument("--qdl", help="qdl 可执行文件（默认 PATH 中的 qdl）")
    sensor.add_argument("--vendor", type=Path, help="本地 vendor/etc/sensors 目录（9008 模式）")
    sensor.add_argument("--vendor-image", type=Path, help="本地 vendor.img / super 镜像（9008 模式）")
    sensor.add_argument("--sevenz", help="7zz/7z 可执行文件")
    sensor.add_argument("--keep-persist", action="store_true", help="保留读取到的 persist.img")
    sensor.add_argument("--reset", action="store_true", help="读取完成后尝试 qdl reset")
    sensor.add_argument("--timeout", type=float, default=600.0, help="qdl 读取超时（秒）")
    sensor.add_argument("--json", action="store_true")
    sensor.set_defaults(func=cmd_sensors)

    pack = sub.add_parser("pack", help="自动打包 OTA 包与从0刷全量包")
    pack_sub = pack.add_subparsers(dest="pack_command", required=True)

    ota = pack_sub.add_parser("ota", help="生成 OTA 更新包")
    ota.add_argument("--candidate", type=Path, required=True, help="TurnipMetal 候选目录")
    ota.add_argument("--out", type=Path, required=True, help="输出的 OTA zip 文件")
    ota.add_argument("--sensors", type=Path, help="sensors 输出目录或 erhai-sensors.pack")
    ota.add_argument("--ota-tool", type=Path, help="y700-ota 可执行文件")
    ota.add_argument("--ota-license", type=Path, help="y700-ota 许可文件")
    ota.add_argument("--label", help="包标签（默认 TurnipMetal 03）")
    ota.add_argument("--json", action="store_true")
    ota.set_defaults(func=cmd_pack_ota)

    full = pack_sub.add_parser("full", help="生成从0刷全量包（首装材料）")
    full.add_argument("--candidate", type=Path, required=True, help="TurnipMetal 候选目录")
    full.add_argument("--out", type=Path, required=True, help="输出的全量 zip 文件")
    full.add_argument("--sensors", type=Path, help="sensors 输出目录或 erhai-sensors.pack")
    full.add_argument("--inputs", type=Path, help="y700_build/full.py pack 生成的首装输入归档")
    full.add_argument("--gpt", type=Path, action="append", default=[])
    full.add_argument("--disk", type=Path)
    full.add_argument("--stock", type=Path)
    full.add_argument("--board", type=Path)
    full.add_argument("--repo-root", type=Path, help="仓库检出路径（调用 y700_build/full.py）")
    full.add_argument("--label", help="包标签（默认 TurnipMetal 03）")
    full.add_argument("--json", action="store_true")
    full.set_defaults(func=cmd_pack_full)

    both = pack_sub.add_parser("all", help="一次生成 OTA 包与从0刷全量包")
    both.add_argument("--candidate", type=Path, required=True, help="TurnipMetal 候选目录")
    both.add_argument("--out-dir", type=Path, required=True, help="输出目录")
    both.add_argument("--prefix", help="输出文件名前缀")
    both.add_argument("--sensors", type=Path, help="sensors 输出目录或 erhai-sensors.pack")
    both.add_argument("--ota-tool", type=Path)
    both.add_argument("--ota-license", type=Path)
    both.add_argument("--inputs", type=Path, help="y700_build/full.py pack 生成的首装输入归档")
    both.add_argument("--gpt", type=Path, action="append", default=[])
    both.add_argument("--disk", type=Path)
    both.add_argument("--stock", type=Path)
    both.add_argument("--board", type=Path)
    both.add_argument("--repo-root", type=Path)
    both.add_argument("--label")
    both.add_argument("--json", action="store_true")
    both.set_defaults(func=cmd_pack_all)

    for command in (ota, full, both):
        command.add_argument("--version", dest="pack_version", default=DEFAULT_PACKAGE_VERSION,
                             help="默认要求 BOOT.BIN 版本为 %(default)s，历史候选须显式指定匹配版本")

    rel = sub.add_parser("release", help="打包 UniToolKit 发布归档")
    rel.add_argument("--out", type=Path, required=True, help="输出目录")
    rel.add_argument("--version", help="核对 UniToolKit/VERSION，可带 v 前缀")
    rel.add_argument("--tag", help="发布标签（写入发布说明）")
    rel.add_argument("--repo-root", type=Path)
    rel.add_argument("--json", action="store_true")
    rel.set_defaults(func=cmd_release)

    verify = sub.add_parser("verify-release", help="离线核验工具 ZIP、摘要、清单和版本，不解压或执行")
    verify.add_argument("archive", type=Path)
    verify.add_argument("--expected-sha256", required=True, help="独立可信来源的归档 SHA-256")
    verify.add_argument("--version", default=__version__, help="预期工具版本，历史归档需明确指定")
    verify.set_defaults(func=cmd_verify_release)

    scope = "仅做 KC/DT 版本与输入预检，不验证完整镜像或实机更新"
    candidate = sub.add_parser("verify-candidate", help=scope, description=scope)
    candidate.add_argument("--candidate", type=Path, required=True)
    candidate.add_argument("--expected-sha256", required=True, help="独立可信来源的 BOOT.BIN SHA-256")
    candidate.add_argument("--version", default=DEFAULT_PACKAGE_VERSION, help="预期候选版本，历史候选需明确指定")
    candidate.set_defaults(func=cmd_verify_candidate)

    status = sub.add_parser("candidate-status", help="只读查询主线 TM130、历史 TM100/TM110/TM120 源码或既有安装候选")
    status.add_argument("--version", default=PROJECT_SOURCE_VERSION, choices=(DEFAULT_PACKAGE_VERSION, *_SOURCE_REPORTS, *_PARTIAL_GRAPHICS),
                        help="选择待说明的源码版本（默认 %(default)s）；不改变既有打包匹配")
    status.add_argument("--display-report", type=Path, help="TM100 --display-out 生成的 display-verification.json")
    status.add_argument("--expected-sha256", help="独立记录的显示报告 SHA-256")
    status.add_argument("--json", action="store_true")
    status.set_defaults(func=cmd_candidate_status)

    ver = sub.add_parser("version", help="显示 UniToolKit 版本")
    ver.set_defaults(func=cmd_version)
    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    try:
        return int(args.func(args) or 0)
    except (
        sensors.SensorError,
        devices.DeviceError,
        edl.EdlError,
        packaging.PackageError,
        release_module.ReleaseError,
        zipfile.BadZipFile,
        zlib.error,
        OSError,
        ValueError,
    ) as error:
        print("STOP: " + str(error), file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
