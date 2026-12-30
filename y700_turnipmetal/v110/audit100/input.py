# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""R91--110: distinct Linux host tests of actual FC source, no device I/O."""
from __future__ import annotations
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess as sp
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
D = "y700-macos/drivers"
SE = f"{D}/soc/sensors/Sm8750Sensors"
ROT = f"{D}/soc/sensors/Sm8750Rotate"
TOUCH = f"{D}/board/erhai/touch"
KEY = f"{D}/board/erhai/keyboard"
BUTTON = f"{D}/board/erhai/input/ErhaiButtons"
COMMON = f"{D}/common/include"
VIDEO = f"{D}/soc/video"
BOARD = "y700-macos/boards/erhai/board.toml"
SENSOR_GEN = f"{D}/soc/sensors/board-header.py"
TOUCH_GEN = f"{TOUCH}/board-header.py"
POWER = "power/candidate/PowerValues.h"
PIN = "7fd1e81b41c9795f7cb82776fdac843db0c66813"

# source paths qualified by origin so the parent can revalidate digests.
def repo(*paths: str) -> list[str]: return ["repo/"+p for p in paths]
def stage(*paths: str) -> list[str]: return ["stage/"+p for p in paths]
def gen(*paths: str) -> list[str]: return ["generated/"+p for p in paths]

# These headers and portable translation units are not altered when the FC
# touch/sensors/video candidates are derived from PIN. Assert exact bytes.
PINNED = [
    f"{SE}/{f}" for f in ("SensorsOrient.c","SensorsOrient.h","SensorsFixed.c","SensorsFixed.h","SensorsPolicy.c","SensorsPolicy.h")
] + [f"{TOUCH}/TouchScreenHid.h",f"{TOUCH}/StylusHid.h",f"{COMMON}/TouchRotation.h",
     f"{TOUCH}/board-header.py",f"{COMMON}/Sm8750DspMemory.h",SENSOR_GEN,BOARD,
     f"{KEY}/HidReports.h",f"{KEY}/PogoContacts.h",f"{KEY}/CoverAttach.h",f"{KEY}/PogoProtocol.h",
     f"{VIDEO}/VideoGeometry.h",f"{VIDEO}/VideoStreamState.h",f"{VIDEO}/vt/Sm8750VideoCaps.h"]

TOUCH_SOURCES = repo(f"{TOUCH}/TouchScreenHid.h",BOARD,TOUCH_GEN)+gen("TouchBoard.h")
PEN_SOURCES = repo(f"{TOUCH}/StylusHid.h",f"{COMMON}/TouchRotation.h")
SFX = repo(f"{SE}/SensorsFixed.c",f"{SE}/SensorsFixed.h")
ORIENT = repo(f"{SE}/SensorsOrient.c",f"{SE}/SensorsOrient.h")
POLICY = repo(f"{SE}/SensorsPolicy.c",f"{SE}/SensorsPolicy.h",BOARD,SENSOR_GEN,f"{COMMON}/Sm8750DspMemory.h")+gen("ErhaiSensorsBoard.h")
GEOMETRY = repo(f"{VIDEO}/VideoGeometry.h",f"{VIDEO}/vt/Sm8750VideoCaps.h")
STREAM = repo(f"{VIDEO}/VideoStreamState.h")
# Purpose, population, source bytes actually compiled, independent comparison, boundary.
ROUNDS = {
  91: ("姿态候选稳定期跨32位毫秒边界", "6个重力方向×3个接近2^32ms的起点；第249/250ms判定",
       ORIENT, "以公开250ms阈值和6种方向为独立参照", "纯方向状态机，不代表物理传感器采样或系统实际旋转。"),
  92: ("显示旋转策略两级计时相互约束", "四边×三组64位时间起点；先600ms稳定后再次请求，检验1000ms最小发布间隔",
       POLICY, "独立期望时间线与角度表", "只测试旋转请求策略，不调用显示服务。"),
  93: ("采样率比值恰在两个浮点值中点", "6种2的幂分母×8192个精确半途分子，奇偶尾数交替",
       SFX, "二进制偶数尾数整数参照", "仅 IEEE-754 binary32 转换，不宣称传感器实际采样率。"),
  94: ("气压定点换算精确舍入", "有符号半途点及其相邻float；300–1100hPa每1/8hPa及相邻float",
       SFX, "long double独立算术，逐点严格比较而非旧测试±1容差", "合成数值；不代表气压计精度。"),
  95: ("轴变换与逆变换保持三分量", "所有6个排列×8个符号组合；每种195组非饱和值",
       SFX, "数学逆排列及符号逆变换", "非饱和普通值；未涉及INT32_MIN饱和值或物理标定。"),
  96: ("触摸屏坐标独立缩放/量化单调性", "9个坐标轴长度，包括横竖长短边、单位长度和两端外侧；逐点遍历",
       TOUCH_SOURCES, "64位归一化除法+单调性", "只测试尺寸映射，不发送HID报告。"),
  97: ("键盘HID输入、输出及消费键报告宽度独立解码", "实际短项描述符全部字段，报告ID5/6、输入64/32bit、LED输出8bit、其他ID不存在",
       repo(f"{KEY}/HidReports.h"), "独立HID短项扫描器与键盘/LED规范字段", "解析静态描述符，不声称 macOS IOHID 匹配驱动。"),
  98: ("键盘接驳失败后需新分离证据才重臂", "25种高电平连续样本数×24种低电平样本数；每轮先30个低样本",
       repo(f"{KEY}/CoverAttach.h"), "根据20次重检分离/6次正常连接阈值建期望", "虚拟线电平状态，不操作电源或连接设备。"),
  99: ("触摸板批报内交叉重复触点不得丢失抬指", "1024种五记录序列，两个slot交替按下/抬起，比较发布快照及保留坐标",
       repo(f"{KEY}/PogoContacts.h",f"{KEY}/PogoProtocol.h"), "独立两槽快照与过渡账本", "普通五触点以内报告，未读取串口。"),
  100: ("触摸板手动停用跨周期保存/断开清空", "4^6个断开、开启、关闭、未知状态序列；每步遍历awake/已发送组合",
       repo(f"{KEY}/CoverAttach.h"), "布尔偏好状态机", "仅合成生命周期；没有发送控制命令。"),
  101: ("触控笔HID有效位、压力、倾角和LE字段", "32种开关组合×7压力等级×7倾角，含边界值；十字节编码/解码和容量尾端",
       PEN_SOURCES, "HID字节字段独立参照及编码解码契约", "合成笔样本，不宣称笔电气兼容。"),
  102: ("笔传感器到旋转面板坐标/倾角方向一致性", "5×5位置×0/90/180/270°，统一长宽归一化矩阵",
       PEN_SOURCES, "独立单位正方形旋转、缩放及带符号向量", "纯几何，不代表实物横屏标定。"),
  103: ("触控旋转angle跨线程提交边界", "600轮两线程同步发布；每次仅frame线程更新shown，按接触时点检查计数",
       repo(f"{COMMON}/TouchRotation.h"), "按确定性同步时间线独立计算最新角度和变化数", "用C++ barrier限定观察时点；非TSan，非IOKit并发验证。"),
  104: ("电源键在唤醒重置后丢弃暂挂报告", "两种hold策略×三种按住时长×8种键掩码，重置前后验证不会虚构短按",
       stage(f"orientation/{BUTTON}/PowerKey.h",f"orientation/{BUTTON}/HidReports.h"),
       "对公开reset契约逐状态检查", "只执行软件PowerKey，不触发系统电源行为。"),
  105: ("电池估计时间尚未可用及分钟饱和哨兵", "已知/未知×11组分钟量级×65个半分钟邻值",
       stage(POWER), "独立四舍五入及65535未知/65534最大区分", "只读遥测映射，不测试电池或充电。"),
  106: ("弱源持续放电告警需满30秒并跨32位边界", "三个低电量百分比×三组64位时间起点；起点、29999、30000ms",
       stage(POWER), "独立报警门槛与持续时间模型", "只执行普通电量遥测视图，不改变电源状态。"),
  107: ("解码混合异步/同步准入FIFO不得越过尚未发布队头", "32种五AU异步暂挂组合；按序发布并走submit、EBD、no-output、retire",
       STREAM, "队列接受次序独立参照及输入token回收", "只运行宿主ledger，未连接媒体/固件。"),
  108: ("同步视频完成发射/ACK/超时时序下唯一所有者", "send/ACK/超时/成功回复共16种组合，重复发射与第二回复",
       STREAM, "独立完成事件顺序和8000ms上限模型", "普通软件状态机，不代表真实客户端或媒体流。"),
  109: ("解码NV12/P010线性双平面布局独立校核", "4codec×2depth×6宽×6高, 包括native形状；验证stride、UV起点和4KiB总长",
       GEOMETRY, "独立行对齐/色度高度和容量公式", "只绘制内存几何，无硬件解码及10bit目标能力结论。"),
  110: ("解码几何重配置失败时旧字段不得残留", "3codec×5depth×5宽；先构造有效1920×1080再重配置",
       GEOMETRY, "契约独立成功/失败判定及字段清零", "只测试Geometry，不推断所有运行时会话错误恢复。")
}

# Probe only unreachable/non-contract timestamp reversals as extra, explicitly
# not counted in the PASS populations. Each current production caller uses a
# monotonic arrival clock, not a wall-clock field from an input packet.
DISCONTINUITIES = {
  91: ("host_synthetic_discontinuity_outside_monotonic_caller",
       "SensorsStream.c now(e) -> ssNow/nowMs (Sm8750Sensors.cpp) -> mach_absolute_time; local arrival time, not SSC event stamp.",
       repo(f"{SE}/SensorsStream.c",f"{SE}/Sm8750Sensors.cpp")),
  92: ("host_synthetic_discontinuity_outside_monotonic_caller",
       "sm8750-rotated.m nowMs uses CLOCK_UPTIME_RAW -> par_step (AutoRotate.c) -> ps_rotation_step.",
       repo(f"{ROT}/AutoRotate.c",f"{ROT}/daemon/sm8750-rotated.m")),
  106: ("host_synthetic_discontinuity_outside_monotonic_caller",
        "ErhaiPower.cpp uptimeMs uses mach_absolute_time -> sample -> publish -> PowerSource.cpp apply -> reserve; afterWake clears Reserve state.",
        stage("power/candidate/ErhaiPower.cpp","power/candidate/PowerSource.cpp"))
}

def sha(p: Path) -> str: return hashlib.sha256(p.read_bytes()).hexdigest()

def run(stage: Path, work: Path) -> dict:
    stage,work = Path(stage).resolve(),Path(work).resolve()
    work.mkdir(parents=True,exist_ok=True)
    if (work/"input-native").exists():
        raise ValueError("input-native output already exists")
    out=work/"input-native";out.mkdir()
    def path(p: str) -> Path:
        scope,rel=p.split("/",1)
        return {"repo":ROOT,"stage":stage,"generated":out}[scope]/rel
    def digests(items: list[str]) -> dict[str,str]:
        return {p:sha(path(p)) for p in items}
    for p in PINNED:
        expected=sp.check_output(["git","-C",str(ROOT),"show",f"{PIN}:{p}"])
        if (ROOT/p).read_bytes()!=expected:raise ValueError("unpinned unchanged FC source "+p)
    for f in ("PowerKey.h","HidReports.h"):
        a=(ROOT/BUTTON/f).read_bytes();b=(stage/"orientation"/BUTTON/f).read_bytes()
        if a!=b:raise ValueError("generated FC button source mismatch "+f)
    for generator,header in ((SENSOR_GEN,"ErhaiSensorsBoard.h"),(TOUCH_GEN,"TouchBoard.h")):
        sp.run([sys.executable,"-B",str(ROOT/generator),str(ROOT/BOARD),str(out/header)],check=True)
    cc=os.environ.get("Y700_HOST_CC","gcc")
    cxx=os.environ.get("Y700_HOST_CXX","g++")
    common=["-Wall","-Wextra","-Werror","-O1","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all"]
    if sys.platform.startswith("linux"):common+=["-fno-pie"]
    cflags=["-std=c11",*common]
    cxxflags=["-std=c++20",*common,"-pthread"]
    if sys.platform.startswith("linux"):cxxflags += ["-no-pie"]
    objs=[]
    for name in ("SensorsOrient","SensorsFixed","SensorsPolicy"):
        obj=out/(name+".o");objs.append(obj)
        sp.run([cc,*cflags,"-I",str(out),"-I",str(ROOT/COMMON),"-c",str(ROOT/SE/(name+".c")),"-o",str(obj)],check=True)
    exe=out/"probe"
    includes=[ROOT,out,ROOT/SE,ROOT/COMMON,ROOT/TOUCH,ROOT/KEY,stage/"orientation"/BUTTON,ROOT/VIDEO,stage/"power/candidate"]
    probe=HERE/"input_probe.cpp"
    sp.run([cxx,*cxxflags,*[x for q in includes for x in ("-I",str(q))],str(probe),*[str(p) for p in objs],"-o",str(exe)],check=True)
    env=dict(os.environ,ASAN_OPTIONS="detect_leaks=0:halt_on_error=1",UBSAN_OPTIONS="halt_on_error=1")
    toolchain={"cc":sp.check_output([cc,"--version"],text=True).splitlines()[0],
               "cxx":sp.check_output([cxx,"--version"],text=True).splitlines()[0]}
    def invoke(r:int, *,retreat:bool=False)->dict:
        result=sp.run([str(exe),str(r)]+(["retreat"] if retreat else []),text=True,capture_output=True,env=env,timeout=90)
        raw=result.stdout+result.stderr
        (out/(str(r)+("-retreat" if retreat else "")+".log")).write_text(raw)
        m=re.search(r"^round=(\d+) checks=(\d+) mismatches=(\d+)$",result.stdout,re.M)
        if not m or int(m[1])!=r or result.stderr or result.returncode not in (0,2) or (result.returncode==0)!=(int(m[3])==0):
            raise RuntimeError(f"unexpected native probe exit {r}: {raw[-2000:]}")
        return {"checks":int(m[2]),"mismatches":int(m[3]),"exit":result.returncode,
                "log_sha256":hashlib.sha256(raw.encode()).hexdigest(),"log":raw.strip()}
    results={}
    for r,(title,pop,files,compare,limit) in ROUNDS.items():
        result=invoke(r)
        row={"round":r,"title_zh":title,"purpose":title,"input":pop,"source_files":digests(files),
             "probe_sha256":sha(probe),"base_unchanged_fc":PIN,
             "checks":result["checks"],"mismatches":result["mismatches"],
             "comparison_type":"independent_contract_oracle","comparison_result":compare,
             "result":result,"status":"PASS" if not result["mismatches"] else "FAIL","limits":limit,
             "flags":{"c":cflags,"cxx":cxxflags,"runtime":{"ASAN_OPTIONS":env["ASAN_OPTIONS"],"UBSAN_OPTIONS":env["UBSAN_OPTIONS"]}},
             "toolchain":toolchain}
        if r in DISCONTINUITIES:
            typ,caller,paths=DISCONTINUITIES[r]
            row["extra_comparison"]={"kind":typ,"real_caller_monotonic":True,"call_path":caller,
                                     "call_path_sources":digests(paths),"result":invoke(r,retreat=True),
                                     "not_counted_in_normal_round":True,"production_bug":False}
            row["limits"]+=" 额外合成时钟回退反例单列；实际调用者使用单调时钟，未证当前生产路径可达。"
        results[str(r)]=row
        print(f"R{r}: {row['status']} {row['checks']} checks, {row['mismatches']} mismatches",flush=True)
    (out/"verification.json").write_text(json.dumps(results,indent=2,ensure_ascii=False)+"\n")
    return results

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--stage",type=Path,required=True)
    p.add_argument("--out",type=Path,required=True)
    a=p.parse_args()
    if a.out.exists():p.error("requires a new output directory")
    result=run(a.stage,a.out)
    return int(any(v["status"]!="PASS" for v in result.values()))

if __name__=="__main__":sys.exit(main())
