#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""R151–170: real calibrated FC camera and portable FC VPU source replay.
No frameworks, device files, actual images, target links or installation.
"""
from __future__ import annotations
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import subprocess as sp
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
V100 = ROOT / "y700_turnipmetal/v100"
PIN = "7fd1e81b41c9795f7cb82776fdac843db0c66813"
SPEC = {
151:("对焦控制器校准区间规范化", "Elden calibrated camera/ErhaiCameraAf.h::erhaiAfInit","6种远点DAC×7种近点DAC，含倒置、窄区间、越界以及旧状态污染", "1023界限、32最小跨度及默认120/760的独立整数区间模型"),
152:("手动对焦不受自动场景变化影响", "Elden calibrated camera/ErhaiCameraAf.h::erhaiAfSetManual,erhaiAfUpdate","7个指令DAC，40个不同合成亮度和清晰度样本","明确1023饱和阈值与manual hold的稳定输出，每次保留输出哨兵"),
153:("机械稳定及流水线延迟期间不污染粗扫最大值", "Elden calibrated camera/ErhaiCameraAf.h::erhaiAfUpdate","5种settle帧×3个合法扫描范围，稳定窗口注入大幅虚假峰值","独立步长计划与已确认粗扫最大值账本；不采纳settle帧"),
154:("锁定对焦重触发精确门槛及连续帧去抖", "Elden calibrated camera/ErhaiCameraAf.h::erhaiAfUpdate","7级清晰度×7级亮度跨阈值×3个先前streak；先插入正常帧再连续5个输入","百分比界限75/145/22及五帧阈值，独立判定每次状态"),
155:("锁定冷却期不产生动作且参考值只增", "Elden calibrated camera/ErhaiCameraAf.h::erhaiAfUpdate","3级初始清晰度×2级亮度，15帧非单调值","独立前缀最大值、首次亮度和剩余冷却期账本"),
156:("同Bayer相位梯度及噪声门限定量核验", "Elden calibrated camera/EldenSharpness.h::erhaiIspFocusScoreLinearScalar","3宽×3高×3横斜率×3纵斜率×5噪声门槛的合成平面","线性函数的步长4差分闭式公式，以及实际中心样本算术平均"),
157:("锐度ROI越过画面边缘与空交集", "Elden calibrated camera/EldenSharpness.h::erhaiIspFocusScoreLinearScalar","5种X×5种Y×4宽×4高；含最小ROI拒绝及完全出界","枚举每一个可合法取±2邻点的中心；独立累计能量与均值"),
158:("相机租约只获取最旧的Ready槽", "FC CameraLease.h::leaseOldest","64种三槽状态组合×6种序号排列","独立时间序选择与槽状态账本，其他槽保持不动"),
159:("普通帧释放需要准确租约代次", "FC CameraLease.h::releaseLease","4种当前状态×5槽×3版本×3序列；重复释放","明确Held、有效槽、ABI版本与准确序列四条件，重复释放无副作用"),
160:("ISP纵横比例中心裁剪与Bayer对齐", "FC calibrated ErhaiCameraIsp.h::erhaiIspCropRect","5宽×4高×5目标宽×4目标高，包括实际FC后摄宽2104","枚举一边保持完整且另一边最大合法偶数长度，比较中心起点"),
161:("RAW10只解包请求行且保持旋转和padding", "FC calibrated ErhaiCameraIsp.h::erhaiIspUnpackRows","4宽×2高×2行padding×2旋转×4黑位，只执行子条带","独立生成10位像素与四像素五字节MIPI布局；按坐标逆变换逐像素比较并验证未请求行及尾部"),
162:("降噪历史的几何生命周期及重复释放", "FC calibrated ErhaiCameraIsp.h::erhaiIspDenoiseEnsure,DenoiseReset,DenoiseFree","3宽×3高；同几何、等大小转置、非法奇宽、清除及两次free","内存地址与容量账本、几何变化使历史无效、失败时保留原历史"),
163:("Tone LUT首次并发读一致性", "FC calibrated ErhaiCameraIsp.h::erhaiIspToneLut4096","8个真实宿主线程barrier后首次读完整4096字节","独立双精度Hermite基函数+sRGB数学参照允许1LSB舍入差，线程之间严格逐字节相等"),
164:("视频平面末端几何整数边界", "FC vt/Sm8750VideoVTContract.h::extent","4偏移×5stride×5行数×4行宽×3容量，包含零和64位上限","128位完整末端表达式独立比较"),
165:("线性NV12/P010表面合同的拒绝条件", "FC vt/Sm8750VideoVTContract.h::surface","两位深×两宽×三padding×七场景；短容量、重叠、非线性、平面数/宽度或格式错误","独立最后活跃行计算，恰好足够成功，每个单独变更拒绝"),
166:("奇数tile尺寸保留色度半采样且坐标为偶数", "FC vt/Sm8750VideoVTContract.h::placement","两位深×4X×4Y×5宽×5高；有效与边缘裁剪","独立偶数坐标和矩形包含关系；画布为严格420双平面"),
167:("完整及tile分段复制与发布前cache-clean", "FC vt/Sm8750VideoVTSurface.h::copyPlaced,copyAndPublishSegments,copyTileAndPublishSegments","两位深×两模式×四片段跨度，合成源；奇数tile与有padding目标","逐行构造预期完整数组并比较，所有实际修改的样本落在记录的clean区间内，仅一次finish"),
168:("分段复制窗口失败不发布半成品", "FC vt/Sm8750VideoVTSurface.h::copyPlaced","同几何，确定在首、中、末窗口回调拒绝，不向实际映射写入","失败停止、无finish，所有目标字节仅可保持哨兵或为对应的预期像素；无真实缓存/映射"),
169:("视频完成标志只保留异步及丢帧语义", "FC vt/Sm8750VideoVTContract.h::completionInfo","256个普通flag组合×2图像状态×4返回码","独立位0传递及无图像/错误置位1"),
170:("公共复制入口预检不触发窗口或发布回调", "FC vt/Sm8750VideoVTSurface.h::copyAndPublishSegments","有效原生layout后7种单项无效几何/表面条件","与R165单函数不同，检查真实复制入口的源/目标预检抑制所有副作用，目标逐字节不变"),
}
def digest(p:Path)->str: return hashlib.sha256(p.read_bytes()).hexdigest()

def main():
    ap=argparse.ArgumentParser();ap.add_argument("--stage",required=True,type=Path);ap.add_argument("--out",required=True,type=Path);ap.add_argument("--inputs",required=True,type=Path)
    a=ap.parse_args();out=a.out.resolve();stage=a.stage.resolve()
    if not stage.is_dir() or not (stage/"verification.json").is_file(): raise ValueError("full source replay stage and receipt required")
    if out.exists() or out.is_relative_to(ROOT) or out.is_relative_to(stage) or out.is_relative_to(a.inputs.resolve()): raise ValueError("new external output required")
    out.mkdir(parents=True)
    # These are the exact same production source-only stage functions called by v100/run.py,
    # also preserved in TM110 tree. Not all of v100's driver stages are part of TM110's 24-lane gate.
    sys.path.insert(0,str(V100));sys.path.insert(0,str(ROOT))
    import camera_candidate,video_candidate
    assert camera_candidate.BASE==PIN and video_candidate.BASE==PIN
    result={"source_scope":"v100 retained calibrated-camera and video source-only production staging from current TM110 checkout; pure Linux-host headers, no framework/device/link","source_head":sp.check_output(["git","-C",str(ROOT),"rev-parse","HEAD"],text=True).strip(),"stage_receipt_sha256":digest(stage/"verification.json"),"video_reference_pin":PIN,"rounds":[]}
    def record_failure(reason):
        result["rounds"]=[dict(id=i,title=t,source=s,cases=c,oracle=o,checks=0,mismatches=0,status="BLOCKED",reason=reason) for i,(t,s,c,o) in SPEC.items()]
        (out/"result.json").write_text(json.dumps(result,indent=2,ensure_ascii=False)+"\n")
    try:
        cam=camera_candidate.stage(ROOT,out/"fc_camera")
        v=video_candidate.stage(ROOT,out/"fc_video")
        vroot=v.parents[2]
        board=out/"ErhaiVideoBoard.h"
        gen=[sys.executable,"-B",str(v/"video-pin.py"),str(vroot/"boards/erhai/board.toml"),str(vroot/"pins/vendor-firmware.lock.toml"),str(board)]
        sp.run(gen,check=True)
    except (OSError,ValueError,sp.CalledProcessError) as ex:
        record_failure("public production staging failed: "+str(ex));raise
    executable=out/"media-probe"
    cc=os.environ.get("CXX","g++")
    compile_cmd=[cc,"-std=c++20","-O1","-g","-pthread","-fsanitize=address,undefined","-fno-sanitize-recover=all","-MMD","-MF",str(out/"dependencies.d"),
      "-I",str(out),"-I",str(cam),"-I",str(cam.parents[2]/"userland/camera-extension"),"-I",str(v),"-I",str(v/"vt"),"-I",str(vroot/"drivers/common/include"),str(HERE/"probe.cpp"),"-o",str(executable)]
    result["compile"]=compile_cmd
    result["generator"]=gen
    result["compiler"]=sp.check_output([cc,"--version"],text=True).splitlines()[0]
    with (out/"compile.log").open("wb") as log:
        rc=sp.run(compile_cmd,stdout=log,stderr=sp.STDOUT,check=False)
    if rc.returncode:
        record_failure("compile failed; see compile.log")
        return 1
    deps=(out/"dependencies.d").read_text().replace("\\\n"," ").split(":",1)[1]
    result["dependencies_sha256"]={str(p):digest(p) for p in map(lambda x:Path(x).resolve(),shlex.split(deps))}
    result["stage_sources_sha256"]={str(p.relative_to(ROOT)):digest(p) for p in (V100/"camera_candidate.py",V100/"video_candidate.py",V100/"portrait_encode.py",V100/"camera-wake.patch",ROOT/"y700_camera/stage.py",ROOT/"y700_camera/elden.patch",ROOT/"y700_camera/calibrated/stream.patch")}
    env=dict(os.environ,ASAN_OPTIONS="detect_leaks=0:halt_on_error=1",UBSAN_OPTIONS="halt_on_error=1")
    with (out/"probe.log").open("wb") as log:
        rc=sp.run([str(executable)],stdout=log,stderr=sp.STDOUT,env=env)
    result["returncode"]=rc.returncode
    seen={}
    for m in re.finditer(r"^ROUND (\d+) (\d+) (\d+)$",(out/"probe.log").read_text(),re.M):
        i,n,b=map(int,m.groups())
        if i in seen: raise ValueError("duplicate round ID")
        seen[i]=(n,b)
    for i,(t,s,c,o) in SPEC.items():
        n,b=seen.get(i,(0,0))
        result["rounds"].append(dict(id=i,title=t,source=s,cases=c,oracle=o,checks=n,mismatches=b,status="PASS" if n and not b and rc.returncode in (0,1) and set(seen)==set(SPEC) else ("FAIL" if n and b else "BLOCKED")))
    result["logs_sha256"]={k:digest(out/k) for k in ("probe.log","compile.log","dependencies.d")}
    (out/"result.json").write_text(json.dumps(result,ensure_ascii=False,indent=2)+"\n")
    for r in result["rounds"]: print(f"R{r['id']} {r['status']} {r['checks']} {r['mismatches']}")
    return int(rc.returncode!=0 or any(r["status"]!="PASS" for r in result["rounds"]))
if __name__=="__main__":raise SystemExit(main())
