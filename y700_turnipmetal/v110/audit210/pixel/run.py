#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""R111–130: deterministic host-only FC pixel and composition contracts."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shlex
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
SUB = Path("display/dp/drivers/soc/display/NativeGopDisplay")
ROWS = [
    ("255 分母的全域整数最近舍入","GopCompose.h::mul255","0..255 的全部因子对","独立整数除法 (a*b+127)/255"),
    ("透明层在不透明像素上的颜色通道舍入","GopCompose.h::blendOver","全256个alpha值，每值128组独立确定性RGB；含透明和全不透明端点","逐通道有理数混合、最近整数；不测试硬件光标"),
    ("IEEE binary16 输入到8bit亮度","GopCompose.h::halfToByte","全部65536种位模式，含次正规、无穷、NaN、负零","独立 long double ldexp 解指数和四舍五入，负数/NaN钳制为0"),
    ("扩展范围 b3a8 的三颜色通道次序及原地转换","GopCompose.h::convertSpan","1024个代码，三通道互异排列并比较独立输出/原地输出","384..894线性映射及独立位字段解码"),
    ("末行实际字节范围及无符号溢出边界","GopCompose.h::surfaceRowsFit","长度、偏移、步幅、行大小及高度的9^5组，包括UINT64_MAX与空高","128位乘法和分步加法覆盖最末实际可见字节；不分配任何超大缓冲区"),
    ("相交矩形按像素定义的裁剪","GopCompose.h::intersect","正负坐标、空矩形及不同边长度与固定区域相交","独立整数像素成员关系，两区域同时包含时才出现"),
    ("光标glyph无效范围必须回退","GopCompose.h::glyphRect","越界起点、零面积、超过表面尺寸、错误hotspot及可裁剪尺寸","按可见范围验证hotspot，合法为裁剪glyph，否则整个surface"),
    ("旧/新光标损伤覆盖与分离区域","GopCompose.h::cursorDamage","屏内移动、多种面积及空光标；枚举像素","所有旧与新区域必须被覆盖；拆分成两个区域时不得多写像素"),
    ("脏区域报告的已知性与面板交界","GopCompose.h::dirtyRegion","原生1904×3040、坐标/长度边界65535/65536/65537，报告位开关","独立有效范围、交界面积和坐标"),
    ("实际三段逐行合成：基面缩小、光标离屏及混合","GopCompose.h::composeRow","带行填充的13×7基面、5×4光标、15×10面板；多位置与子行，哨兵","逐像素独立选择底层或黑色，再按透明度混合；未写区不变"),
    ("四层提交对surface引用增退账本","GopCompose.h::applySwap","全部16种mask，每层旧/新指针各三个选择（含空）","独立按层计算最终引用、是否新增或退回引用；同引用不重复计数"),
    ("损伤序号间断一次性消费及32bit回绕","GopCompose.h::SwapSequence","三种起点，全部256种八次连续/跳序","独立前序+1判断，gap首次置位，take后必须被清除"),
    ("损伤审计随机点的排除区域与配额","GopCompose.h::auditPoints","包含1×1、1904×3040，多种配额与覆盖区域，确定种子","边界及排除集合逐点判断；无排除区必须达到配额"),
    ("刷新不得抢占尚未绘制的普通交换工作","GopCompose.h::offer","1024种十次普通/刷新顺序","独立状态：首次接纳、刷新遇普通丢弃、其他合并；被替换serial精确回报"),
    ("合并等待工作仍覆盖双方未绘制损伤","GopCompose.h::mergeJobs","三种kind全组合，全部frameAll与overlayChanged组合","独立较大kind、最新serial以及每像素损伤覆盖"),
    ("延迟提交与被读引用的回收时序","GopCompose.h::admitSwap","三种defer，是否读、是否刷新、是否有工作、是否释放读者引用","独立按完成规则算等待serial、停止刷新及槽占用；不模拟线程调度"),
    ("延迟完成队列绕环后仍按序返回并保存元数据","GopCompose.h::InFlight","5槽队列在32组1000次确定事件中反复装入/退回并跨索引边界","独立std::deque记录和完成serial门槛；校验ID、起始时间、容量和空状态"),
    ("层0关停后再出现必须进行完整合成","GopCompose.h::Pipeline::swapJob","512条8步序列，普通显隐、脏区域允许开关","独立记录是否曾关闭、刷新倒计时、工作content/serial计数"),
    ("拒绝非法行写入后不得修改目标缓冲区","DisplayCopy.h::writeRow","合法640×480、非法矩形边界及行坐标；仅执行被拒绝组","独立矩形与目标边界，拒绝后完整缓冲区字节不变"),
    ("RGB565快速存储路径的非对齐与尾像素","DisplayCopy.h::store565","16种目标偏移、8种源偏移、长度0..40","独立逐通道量化、LE字节写入及前后哨兵；不调用硬件"),
]
def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--stage",required=True,type=Path)
    p.add_argument("--out",required=True,type=Path)
    p.add_argument("--inputs",required=True,type=Path)
    a=p.parse_args()
    stage=a.stage.resolve();out=a.out.resolve()
    if a.out.is_symlink() or out.exists() or out.is_relative_to(ROOT) or out.is_relative_to(stage) or out.is_relative_to(a.inputs.resolve()):
        p.error("new external output directory required")
    if not (stage/"verification.json").is_file():
        p.error("full stage receipt required")
    manifest=json.loads((stage/"display/source-manifest.json").read_text())["files"]
    out.mkdir(parents=True)
    cc=os.environ.get("Y700_HOST_CXX",os.environ.get("CXX","c++"))
    flags=["-std=c++20","-O1","-Wall","-Wextra","-Werror","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DY700_TURNIP_DP=1"]
    if sys.platform.startswith("linux"):
        flags.extend(["-no-pie","-fno-pie"])
    probe=HERE/"probe.cpp";binary=out/"probe";deps=out/"probe.d"
    cmd=[cc,*flags,"-I",str(stage/SUB),"-MMD","-MF",str(deps),str(probe),"-o",str(binary)]
    build=subprocess.run(cmd,text=True,capture_output=True)
    (out/"compile.log").write_text(shlex.join(cmd)+"\n"+build.stdout+build.stderr)
    build.check_returncode()
    actual={}
    for f in shlex.split(deps.read_text().replace(chr(92)+chr(10)," ").split(":",1)[1]):
        path=Path(f).resolve()
        if path==probe.resolve():continue
        if not path.is_relative_to(stage/"display"):
            raise ValueError("non-stage header "+str(path))
        rel=str(path.relative_to(stage/"display"))
        digest=sha(path)
        if manifest.get(rel)!=digest:
            raise ValueError("unrecognized generated FC header "+rel)
        actual[rel]=digest
    if len(actual)<3:
        raise ValueError("expected production FC dependencies")
    result={"scope":"generated TB322FC external-display portable headers; Linux host only; no target links, hardware access or device verification",
            "stage_receipt_sha256":sha(stage/"verification.json"),
            "dependencies":actual,"probe_sha256":sha(probe),"compiler":subprocess.check_output([cc,"--version"],text=True).splitlines()[0],
            "compiler_target":subprocess.check_output([cc,"-dumpmachine"],text=True).strip(),"flags":flags,"rounds":[]}
    env=os.environ|{"ASAN_OPTIONS":"detect_leaks=0:halt_on_error=1","UBSAN_OPTIONS":"halt_on_error=1"}
    for i,(title,source,cases,oracle) in enumerate(ROWS,111):
        proc=subprocess.run([str(binary),str(i)],capture_output=True,text=True,env=env,timeout=90)
        log=out/("R%d.log"%i);log.write_text(proc.stdout+proc.stderr+"returncode="+str(proc.returncode)+"\n")
        metrics=json.loads(proc.stdout) if proc.stdout else {"checks":0,"mismatches":0}
        good=proc.returncode==0 and not proc.stderr and metrics["checks"]>0 and metrics["mismatches"]==0
        result["rounds"].append({"id":i,"title":title,"source":str(SUB/source),"cases":cases,"oracle":oracle,**metrics,"status":"PASS" if good else "FAIL","log_sha256":sha(log)})
        (out/"result.json").write_text(json.dumps(result,ensure_ascii=False,indent=2)+"\n")
        print(f"R{i} {'PASS' if good else 'FAIL'} {metrics}",flush=True)
    if any(x["status"]!="PASS" for x in result["rounds"]):
        return 1
    return 0

if __name__=="__main__":
    sys.exit(main())
