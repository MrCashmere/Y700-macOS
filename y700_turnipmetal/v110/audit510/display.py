# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""R351–R390 portable production display/backlight code, mock lamp bus only."""
import hashlib
import json
import os
from pathlib import Path
import shlex
import subprocess as sp

HERE = Path(__file__).resolve().parent
LAMP = "y700-macos/drivers/board/erhai/backlight/BacklightLogic.h"
GOP = "y700-macos/drivers/soc/display/NativeGopDisplay/"
DPU = "y700-macos/drivers/soc/display/Sm8750Dpu/"
# Titles identify each independent behavior. A rejected transaction can be the
# expected production decision, not a failed test or a claim about real lamps.
CASES = {
    351: ("背光读取亮度11位：低位中保留位不串入码值", LAMP),
    352: ("第二灯初读失败时不写总线，保持调用方已有快照", LAMP),
    353: ("双灯初态不对称，仅为熄灭的一侧补齐设置/延时/使能", LAMP),
    354: ("双灯已开启时改变到满量程亮度仅改亮度字段", LAMP),
    355: ("单侧旧码不同，仅更新该侧亮度，不重复点亮同码灯", LAMP),
    356: ("控制已关闭但亮度及sink残留，清零且无无谓等待", LAMP),
    357: ("双灯非同步关闭：仅关活动侧，等待后清两侧亮度/sink", LAMP),
    358: ("全灭→最小非零码，完整两侧设置及延迟，再启用", LAMP),
    359: ("已亮同码且两侧有效sink不同：零写入并保持原sink", LAMP),
    360: ("模拟成功应答但未保留亮度写入：读回确认拒绝", LAMP),
    361: ("模拟起始设置失败：本阶段双侧均尝试，后续亮度及使能不发", LAMP),
    362: ("模拟亮度低位写失败：不发高位/使能", LAMP),
    363: ("模拟一侧使能写失败：仍尝试另一侧，读回保留两侧实态", LAMP),
    364: ("模拟一侧sink清理失败：另一侧仍清，整体不可报关灯成功", LAMP),
    365: ("就绪/唤醒/显示开关/非零码组合完整真值表", LAMP),
    366: ("亮度与开关请求的强制同步、同态与待决/失败回执组合", LAMP),
    367: ("尚未就绪的同步入口不触碰模拟总线或完成回调", LAMP),
    368: ("持续读取失败时maxRetries限定尝试数及单次完成回执", LAMP),
    369: ("初读失败时新序号抢占旧亮度请求，停止旧重试并同步新关灯请求", LAMP),
    370: ("读取失败后就绪条件被撤销，返回失败且不继续点亮", LAMP),
    371: ("睡眠日志按读回可靠性与双灯状态报告，截断不越过相邻哨兵", LAMP),
    372: ("面板无待决任务时非阻塞begin不改输出、同态请求不入队", GOP+"GopPanelPower.h"),
    373: ("显示任务开始前快速关/开/关请求：合并至最终期望且仅消费一次", GOP+"GopPanelPower.h"),
    374: ("唤醒途中到达新关屏：旧完成不得许可呈现，随后关屏完成", GOP+"GopPanelPower.h"),
    375: ("关屏途中到达新唤醒：旧完成不得放行，真正唤醒之后才呈现", GOP+"GopPanelPower.h"),
    376: ("唤醒途中关/开反转，最终期望同为开仍保留新任务及完成所有权", GOP+"GopPanelPower.h"),
    377: ("GPU fence状态与调用结果优先级全组合、原始序号/截止时间只传一次", GOP+"GopFence.h"),
    378: ("GPU dispatch返回成功但未填写status，不得将该帧误报retired", GOP+"GopFence.h"),
    379: ("物理点距FC原生与缩放几何、半点最近舍入、未知毫米宽度", [GOP+"GopDensity.h", "y700-macos/boards/erhai/board.toml"]),
    380: ("FrameInfo非顺序读取：实际五名称、count/mask、完整清尾与相邻哨兵", GOP+"GopFrameInfo.h"),
    381: ("FrameInfo越界查询在前一成功之后仍清空旧键并公布错误路径元数据", GOP+"GopFrameInfo.h"),
    382: ("诊断BusyCounts四个宿主线程按原因原子递增、返回序号无丢失无重复", [GOP+"GopShotDiagnostics.h", DPU+"Sm8750DpuFlipClient.h"]),
    383: ("实际cachePages检查整个非连续backing及掩码外位：不因早期失配提前结束", DPU+"DpuClean.h"),
    384: ("cacheEligibility要求精确表面模式与全有效页属性；空backing不算可跳清理", DPU+"DpuClean.h"),
    385: ("CleanEpoch全组合：实际初始化位、原因、清理/复核/回退/屏障调用顺序", DPU+"DpuClean.h"),
    386: ("两个留存surface slot的cache epoch独立生命周期，失败及handoff不串槽", DPU+"DpuClean.h"),
    387: ("真实cachePages全清理后重新检查时页属性变化触发回退，恢复后重初始化", DPU+"DpuClean.h"),
    388: ("清理回退拒绝仍保留原失败原因，后续回退成功仅清当前范围", DPU+"DpuClean.h"),
    389: ("全backing清理失败但range成功绝不初始化，随后可重试全清理才复用", DPU+"DpuClean.h"),
    390: ("帧间隔直方图饱和桶不污染总数/统计，累计时长饱和后仍接纳新桶", DPU+"DpuCadence.h"),
}

def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()

def run(ctx):
    root = Path(ctx.root).resolve()
    out = Path(ctx.out).resolve()/"display"
    out.mkdir()
    compiler = shlex.split(os.environ.get("Y700_HOST_CXX", os.environ.get("CXX", "c++")))
    exe = out/"display_probe"
    fixture = HERE/"display_probe.cpp"
    flags = ["-O1","-g","-std=c++17","-Wall","-Wextra","-Werror",
             "-fsanitize=undefined","-fno-sanitize-recover=all","-pthread"]
    cmd = [*compiler,*flags,"-I",str((root/LAMP).parent),
           "-I",str(root/GOP),"-I",str(root/DPU),str(fixture),"-o",str(exe)]
    version = sp.check_output([*compiler,"--version"],text=True).splitlines()[0]
    compiled = sp.run(cmd,stdout=sp.PIPE,stderr=sp.STDOUT,timeout=120)
    (out/"compiler.log").write_bytes(("$ "+shlex.join(cmd)+"\n").encode()+compiled.stdout)
    compiled.check_returncode()
    proc = sp.run([str(exe)],stdout=sp.PIPE,stderr=sp.PIPE,timeout=60,
                  env={**os.environ,"UBSAN_OPTIONS":"halt_on_error=1"})
    (out/"observations.log").write_bytes(proc.stdout)
    (out/"runtime-stderr.log").write_bytes(proc.stderr)
    paths = sorted({p for title,source in CASES.values()
                      for p in ([source] if isinstance(source,str) else source)})
    provenance = {"scope": "portable FC production headers; mock I2C lamp bus or pure callbacks",
                  "compiler":version,"flags":flags,"returncode":proc.returncode,
                  "fixture_sha256":sha(fixture),"source_sha256":{p:sha(root/p) for p in paths},
                  "raw_stdout_sha256":sha(out/"observations.log"),
                  "raw_stderr_sha256":sha(out/"runtime-stderr.log"),
                  "vector_format":"row=ID|actual comma-separated uint64 values|expected comma-separated uint64 values",
                  "lamp_trace_encoding":"write=1000000+100000*lamp+256*reg+value; callback delay=2000000+ms; no device API",
                  "sanitizers":"UBSan fail-fast; no ASan/LSan/TSan claims",
                  "device":"NOT RUN"}
    (out/"display-provenance.json").write_text(json.dumps(provenance,sort_keys=True,ensure_ascii=False,indent=2)+"\n")
    observed = {}
    for line in proc.stdout.decode().splitlines():
        rid,act,exp = line.split("|")
        rid = int(rid)
        if rid in observed:
            raise AssertionError(f"duplicate R{rid} in portable display probe")
        observed[rid] = ([int(x) for x in act.split(",") if x],
                         [int(x) for x in exp.split(",") if x])
    if sorted(observed) != list(range(351,391)):
        raise AssertionError(f"incomplete display observations: {sorted(observed)} running {exe.name}")
    for rid,(actual,expected) in sorted(observed.items()):
        title,source = CASES[rid]
        ctx.row(rid,title,source,actual,expected)
    proc.check_returncode()
