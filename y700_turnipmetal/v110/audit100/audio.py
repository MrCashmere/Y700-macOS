#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Independently replay ordinary FC audio functions (no devices, recordings, or real DSP)."""
from pathlib import Path
import argparse,hashlib,json,os,subprocess as sp,sys
HERE=Path(__file__).resolve().parent
PINS=json.loads((HERE/'audio-pins.json').read_text())
ROWS={
11:('环形写入只覆盖指定帧','1–7680 帧环，1/2/4声道，跨末尾或多圈；哨兵边界与完整预期数组','AudioTiming.h'),
12:('环形读出保持源和目标尾','五种环长度含原生7680，三种声道与跨界读，源不动且尾哨兵不动','AudioTiming.h'),
13:('播放消费后精准清零','四种环长度、不同起点/长度/声道，重复清零幂等并保留区间外样本','AudioTiming.h'),
14:('输入级别两种浮点标量编码','65个精确二进制分数（含0/1），Float32/64位模式独立数值舍入；负数、>1和无穷拒绝','AudioControl.h'),
15:('输入输出音量和静音的独立整数合同','0–129整型区间、输入/输出控制与各自property keys、输出拒绝Float64','AudioControl.h'),
16:('DSP接收环的满队列回压与重用','容量1/3/8/17各1024步，独立deque对照次序、满计数、清空','AudioRecovery.h'),
17:('链路边沿事件计数回绕','四个初始down计数含UINT32_MAX，每个256次三连相同状态和反复连接/断开','AudioRecovery.h'),
18:('fatal报告序号绕回的链路恢复时序','三个fatal计数含回绕，故障后32次同链路健康样本不恢复，实际下线/上线后才允许Back','AudioRecovery.h'),
19:('不确定关闭的旧映射账本','三组handle，8类清理超时/已断链/undo拒绝组合，再模拟新会话reset','AudioRecovery.h'),
20:('放大器就绪重试仅针对实际本地故障','全部9种序列错误值范围与undo计数组合，模拟探测成功/失败/再次成功','AudioRecovery.h'),
21:('输出空间不足不抢占PCM周期槽','播放/采集，八种深度，零容量构包错误后逐字节比较原pump状态及普通提交满载','AudioSequence.c'),
22:('周期超时计时器32位回绕','播放/采集，五个时钟起点含回绕、4种迟限；精确边界和完成后不再超时','AudioSequence.c'),
23:('连续采集短帧统计跨槽复用','8种相位，32次合法PCM返回；独立累加最小最大样本字节/偏移及短/空次数','AudioSequence.c'),
24:('乱序PCM完成仍尊重下一个循环保留槽','2–16槽及每种深度，256步确定序列；独立占用账本对照所有槽','AudioSequence.c'),
25:('DSP普通过程错误仅退还槽不计成功','播放/采集；4种非零状态，同队列其他周期正常完成','AudioSequence.c'),
26:('待决本地动作取消后才反向回滚','1–7次待决返回，取消后不继续之后的步骤；核查精确回调顺序','AudioSequence.c'),
27:('待决反向动作失败仍执行更早清理','1–7次待决undo，模拟普通本地失败，确保本动作只退出一次并继续前一步','AudioSequence.c'),
28:('部分成功的local启动失败仍回滚该动作','三个合成本地步骤，中间失败，检查失败步、回调序及错误账本','AudioSequence.c'),
29:('正常停止逆序且重复调用无副作用','1/2/3局部步骤正常结束；每种32次重复timeout/abort/next，回调记录不再变化','AudioSequence.c'),
30:('等待DSP答复时链路丢失只清理本地','合成DSP构包成功，等待中/超时后断链，验证不发远端undo而本地已建步骤释放','AudioSequence.c')
}
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def run(stage,work):
    work=Path(work);work.mkdir(parents=True,exist_ok=True)
    root=Path(stage)/'audio-gain/audio/y700-macos';a=root/'drivers/soc/audio';sc=a/'Sm8750Audio'
    dependencies={}
    for name,digest in PINS.items():
        p=root/name
        if not p.is_file() or p.is_symlink() or sha(p)!=digest:raise ValueError('audio input changed: '+name)
        dependencies[name]=digest
    cmd=[sys.executable,'-B',str(a/'board-header.py'),str(root/'boards/erhai/board.toml'),str(work/'ErhaiAudioBoard.h')]
    sp.run(cmd,check=True);generated=sha(work/'ErhaiAudioBoard.h')
    cc=os.environ.get('Y700_HOST_CC',os.environ.get('CC','gcc'))
    cxx=os.environ.get('Y700_HOST_CXX',os.environ.get('CXX','g++'))
    opts=['-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all']
    includes=['-I',str(work),'-I',str(a),'-I',str(sc)]
    commands=[cmd];objects=[]
    for f in ('AudioSequence','Sm8750AudioReach','Sm8750Gpr'):
        obj=work/(f+'.o');objects.append(str(obj))
        command=[cc,'-std=c17',*opts,*includes,'-c',str(sc/(f+'.c')),'-o',str(obj)]
        sp.run(command,check=True);commands.append(command)
    exe=work/'audio'
    command=[cxx,'-std=c++20',*opts,'-Wall','-Wextra','-Werror','-Wno-misleading-indentation','-fno-pie','-no-pie',*includes,str(HERE/'audio.cpp'),*objects,'-o',str(exe)]
    sp.run(command,check=True);commands.append(command)
    result={}
    for n,(title,inputs,source) in ROWS.items():
        env=os.environ|{'ASAN_OPTIONS':'detect_leaks=0:halt_on_error=1','UBSAN_OPTIONS':'halt_on_error=1'}
        p=sp.run([exe,str(n)],capture_output=True,text=True,env=env,timeout=40)
        try:metrics=json.loads(p.stdout)
        except ValueError:raise RuntimeError(f'R{n} malformed/crashed replay: {p.returncode} {p.stderr}')
        if metrics['round']!=n or metrics['checks']<=0 or metrics['mismatches']!=0 or p.returncode or p.stderr:
            raise RuntimeError(f'R{n} failed: {metrics} {p.returncode} {p.stderr}')
        result[str(n)]={**metrics,'status':'PASS','title_zh':title,'input':inputs,'source':source,
          'source_digests':dependencies,'generated_board_header_sha256':generated,'test_sha256':sha(HERE/'audio.cpp'),
          'comparison_type':'independent state/PCM oracle with explicit order, boundary and failure cases',
          'comparison_result':'0 disagreements; not a historical fault or performance claim',
          'limits':'synthetic PCM/ordinary callbacks in Linux host; no recording, real DSP, drivers, Apple HAL or hardware',
          'compile_flags':opts+['C17','C++20'],'runtime_flags':{'ASAN_OPTIONS':env['ASAN_OPTIONS'],'UBSAN_OPTIONS':env['UBSAN_OPTIONS']},'exit':p.returncode}
        print(f"R{n} {metrics['checks']} checks: PASS",flush=True)
    return result
if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--stage',required=True,type=Path);p.add_argument('--out',required=True,type=Path);a=p.parse_args()
    a.out.mkdir()
    results=run(a.stage.resolve(),a.out.resolve()/'work')
    (a.out/'audio-verification.json').write_text(json.dumps(results,ensure_ascii=False,sort_keys=True,indent=2)+'\n')
