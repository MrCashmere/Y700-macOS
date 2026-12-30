#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""R31–R50: independent behavioral checks of portable FC display code."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shlex
import subprocess as sp
import sys
import tempfile

HERE = Path(__file__).resolve().parent
DP = 'display/dp/drivers/soc/dp'
DPU = 'display/dp/drivers/soc/display/Sm8750Dpu'
GOP = 'display/dp/drivers/soc/display/NativeGopDisplay'
AUDIO_ABI = 'bluetooth/source/y700-macos/drivers/common/include'
COLOR = 'display/color'
PANEL = 'display/panel'
BOUND = 'FC 生成源码的宿主行为；没有真实显示器、AUX、DSI、DPU、Apple 目标运行时或实际模式切换。'

# title, input, primary symbols, independent comparison/counterexample.
ROWS = {
    31:('EDID DTD 高位字段与同步位', '三组宽和高、跨字节 porch/sync 高位、8 种同步极性/隔行组合', ['DpEdid.h:parseEdid,appendDtd'], '独立 DTD 编码，逐字段 DpTiming 等值。'),
    32:('EDID 厂商及物理尺寸', '有效 PNP 字母组合、产品编号、含零/非零尺寸、EDID 1.3/1.4', ['DpEdid.h:parseEdid'], '独立 PNP 三字母/LE16/毫米换算；单边为零不得误报尺寸。'),
    33:('DisplayID Type I/VII 时钟单位和 RGB 能力', '3 个时钟、3 revision、Type I/VII、420 标记；合成校验和', ['DpEdid.h:parseDisplayId,appendDisplayIdTiming'], '10 kHz vs 1 kHz 时钟编码；Type VII rev2 420 单独标记，逐字段解码。'),
    34:('CTA 原生 VIC 及重复声明', '8 个基础/扩展 VIC 各三次声明、native 标志', ['DpEdid.h:appendSvd,parseCta'], '原生标志只适用于 VIC 1–64；同一 VIC 只生成一个 timing。'),
    35:('420-only 声明不扩张 RGB 菜单', '6 个 UHD VIC，420VDB 独有与额外 RGB SVD 两种正常 EDID', ['DpEdid.h:parseCta','Y700Dp.h:filterModes','DpExternalModes.h:buildDpExternalModes'], '有/无 RGB SVD 的成对对照；RGB565 是存储格式而不是转换许可。'),
    36:('外屏 refresh16_16 精确取整', '6 个像素时钟 × 4 水平消隐 × 3 垂直消隐', ['DpExternalModes.h:buildDpExternalModes'], 'long double 独立有理数 nearest 舍入；检查 back porch。'),
    37:('模式 ID 重用须匹配完整时序', '两种 porch、两个排列；确切、ID 改变、极性改变、porch 改变', ['Y700Dp.h:select'], '同 ID 但不同 timing 的负例不得选择。'),
    38:('初连基准 VIC16 与无 VIC16 回退', '4 个时序全部 24 排列；有/无标准 1080p60', ['Y700Dp.h:select'], '与顺序无关的基准偏好及近 60Hz 单像素优先。'),
    39:('失败模式仅隐藏完全相同 raster', '新连/原连、同 ID 旧/新 timing 的交叉组合', ['Y700Dp.h:Menu::finish,queue,begin'], '实际状态机；同一失败时序被拒，不同 raster 或新连恢复选项。'),
    40:('短失锁与物理拓扑变化的有界等待', '17 个健康恢复时刻 × 在场状况；世代失效与拓扑变化回调', ['DpRelock.h:waitStable'], '独立 2/15 个等待窗口计数，拓扑或世代失效必须放弃。'),
    41:('S31.32 色彩矩阵编码兼容', '九位置 × 七幅值、正数/补码/可选 sign-magnitude', ['DpuPcc.h:decodeS3132'], 'long double 最近舍入；严格补码路径拒绝旧 sign-magnitude 表示。'),
    42:('有符号色彩矩阵乘法和饱和', '3600 组确定性 ±4 Q16.16 矩阵、精确半步、三组限幅', ['DpuPcc.h:multiply'], '独立 dot product 求和/除法最近舍入与上下限比较，包含负半步。'),
    43:('Gamma 复制曲线白点拟合', '三参考通道、三曲线形状、四幅度比例、零表或不等比例/非单调曲线', ['DpuPcc.h:fitGamma'], '整数可整除缩放基准，非白点曲线拒绝；不模拟 HAL。'),
    44:('PCC S3.15 量化符号', '全部 −1024…1024 与 ±4 饱和附近值；允许/禁止负系数', ['DpuPcc.h:pccWords'], '独立最近舍入、18bit 补码、饱和及负值钳制计数，而非色温测试。'),
    45:('面板缩放跨 seam 全局采样相位', '7 种合法 source 宽 × 9 切分位置（含极窄切分）', ['DpuScale.h:axis'], '根据 ROI+fetch+preload 独立还原全局采样坐标，比较两边相位与抓取边界。'),
    46:('QSEED LUT 轴向阈值选择', '九组倍率门槛的前/中/后，两个方向全组合', ['DpuScale.h:lutRow'], '独立有理数阈值列表 upper_bound；交换横纵轴不变。'),
    47:('FC 全宽光标单 DMA4 映射及裁剪', '12 个 X × 7 个 Y × 3 个 glyph X 偏移 × 2 个 glyph Y 偏移，32×23 光标', ['DpuCursor.h:plan'], 'FC panel.py 生成单光标面，独立逐像素枚举，跨桌面 seam 不重复/截断且第二光标面保持 inactive。'),
    48:('光标 stage/pipe flush 请求转换', '六种屏内/边缘/屏外位置前后交叉、dirty/地址变化/初始状态', ['DpuCursor.h:flushMask'], 'stage 显隐与普通像素重绘两类必要掩码；不提交硬件寄存器。'),
    49:('帧间隔分布的百分位与 band', '覆盖 250µs 分桶边界、长时溢出桶、发布 band 切点并清零', ['DpuCadence.h:Hist::add,pct,bands,clear'], '对原始样本排序与统计；不主张帧率或性能提升。'),
    50:('双路刷新计数差与休眠时间窗', '4 个帧差 × 3 起始计数 × 4 时基（含 U32 wrap 与无单调增量），两种 gate 关闭', ['SleepScanout.h:measureRateGate'], '抽象计数读回、独立微秒速率换算；关门停止后续读，不访问实际时钟。'),
}
GROUPS = [('dp',range(31,41),[DP,GOP,'power/candidate',AUDIO_ABI]),
          ('panel',range(41,51),[PANEL,COLOR,DPU])]

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def compile_group(stage, build, group, include):
    cpp = HERE / ('display_'+group+'.cpp')
    binary = build / group
    dep = build / (group+'.d')
    opts = ['-std=c++20','-O1','-Wall','-Wextra','-Werror',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all']
    if sys.platform.startswith('linux'):
        opts += ['-no-pie','-fno-pie']
    cc = os.environ.get('Y700_HOST_CXX', os.environ.get('CXX','c++'))
    include_paths=[stage / x for x in include]
    args = [cc,*opts,'-MMD','-MF',str(dep),*[f'-I{x}' for x in include_paths],str(cpp),'-o',str(binary)]
    sp.run(args,check=True)
    dependencies={}
    for f in shlex.split(dep.read_text().replace(chr(92)+chr(10),' ').split(':',1)[1]):
        p=Path(f).resolve()
        if p.is_relative_to(stage):
            dependencies[str(p.relative_to(stage))]=sha(p)
        elif p==cpp.resolve():
            continue
        else:
            raise ValueError('external non-system dependency in display probe')
    if not dependencies:
        raise ValueError('no actual generated source dependency')
    return binary,dependencies,sha(cpp),[cc,*opts,'-MMD',*['-I <stage>/'+x for x in include],cpp.name]

def run(stage, work):
    stage=Path(stage).resolve()
    work=Path(work).resolve();work.mkdir(parents=True,exist_ok=True)
    result={}
    env=os.environ|{'ASAN_OPTIONS':'detect_leaks=0:halt_on_error=1','UBSAN_OPTIONS':'halt_on_error=1'}
    with tempfile.TemporaryDirectory(prefix='tm110-display-',dir=work) as t:
        build=Path(t)
        for group,rounds,include in GROUPS:
            binary,deps,probe_sha,cmd=compile_group(stage,build,group,include)
            for n in rounds:
                p=sp.run([str(binary),str(n)],capture_output=True,text=True,env=env,timeout=45)
                row=json.loads(p.stdout)
                if p.returncode or p.stderr or row['mismatches'] or not row['checks']:
                    raise RuntimeError(f'R{n} unexpected host result {p.returncode}: {row}\n{p.stderr}')
                title,inputs,source,comparison=ROWS[n]
                result[str(n)]={**row,'status':'PASS','title_zh':title,'purpose':title,'input':inputs,
                    'source':source,'source_digests':deps,'probe_sha256':probe_sha,
                    'comparison_type':'independent_behavior_oracle','comparison_result':comparison,
                    'limits':BOUND,'compile':cmd,'runtime':{'ASAN_OPTIONS':env['ASAN_OPTIONS'],'UBSAN_OPTIONS':env['UBSAN_OPTIONS']}}
                print(f'R{n}: {row["checks"]} checks; {row["mismatches"]} mismatches',flush=True)
    return result

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--stage',type=Path,required=True);p.add_argument('--out',type=Path,required=True)
    a=p.parse_args();out=a.out.resolve()
    if out.exists() or a.out.is_symlink() or out.is_relative_to(a.stage.resolve()) or out.is_relative_to(HERE.parents[2]):
        p.error('new independent external output required')
    out.mkdir(parents=True)
    result=run(a.stage,out)
    (out/'display-verification.json').write_text(json.dumps(result,ensure_ascii=False,indent=2,sort_keys=True)+'\n')
if __name__=='__main__':main()
