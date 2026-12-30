#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""R171–190: host-only keyboard, direct touch, sensor and power-report replays."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
DRV = ROOT / "y700-macos/drivers"
KEY = DRV / "board/erhai/keyboard"
TOUCH = DRV / "board/erhai/touch"
SENS = DRV / "soc/sensors/Sm8750Sensors"
BOARD = ROOT / "y700-macos/boards/erhai/board.toml"
ROUNDS = {
171:("BLE消费键优先序与填充位隔离","BleReports.h::applyKeys","全部512种9位集合×两种填充位；超过两键不挤进普通键槽","独立按HID描述符排列取前两项，验证Back特殊映射"),
172:("两路Fn与消费键调换顺序的映射锁存","KeyState.h::keyboard,consumer,reports","6种Fn消费键的有序对；先按Fn，再同时按两键，释放Fn及交换、重按","物理键按下时的映射账本，重按才重新选择"),
173:("六键占满时消费转键盘键的恢复","KeyState.h::consumer,reports","16种六普通键窗口×16种修饰组合；媒体Escape因满暂不可见，放开一个普通键","独立六槽优先表，修饰位来自FC板配置的公开位置"),
174:("双BLE队列部分就绪、局部溢出和重新选择","BleReports.h::Inbox,nextReport","两队局部满溢且另一队维持待决；16组1024步定序，入队/选择/清release/按两种就绪门消费","独立双deque与release账本，序号按两就绪门取最早"),
175:("BLE新增触点插入不夺走旧触点身份","BleContacts.h::Decoder::update","4个既有非连续ID的24种排列×5个新触点插入位置","旧ID继续占原槽，新增ID只能用剩余空槽"),
176:("BLE槽复用到MT2双帧释放与重按链","BleContacts.h::releaseReplaced,TrackpadMT.h::InputReport::encode","五槽全占，用全部32种替换掩码产生中间lift和最终down","独立逐槽phase：旧释放7，新按下3，持续4"),
177:("触摸板掌压取消发送失败后的重试","TrackpadFeatures.h::Trackpad::publish","0–11次发送拒绝、掌压未撤去，随后全抬和新按","发送确认才替换已交付快照，抬起必须先于新按"),
178:("触摸板Feature选择器和直接页容量合同","TrackpadFeatures.h::Features::get,set","全部9种合法选择页×开关状态×短/足容量；无效选择不改状态","独立直接页长度与选择器5字节info页"),
179:("触摸板D9奇偶坐标不对称边界","TrackpadFeatures.h::Features::get,TrackpadMT.h::Surface","6种逻辑X×6种逻辑Y，含奇数与有符号边界","独立LE32/LE16解码与D9跨度、Y原点转换"),
180:("MT2时间戳跨21位线格式回绕","TrackpadMT.h::FrameClock,InputReport::encode","五个时基×四按钮掩码×12次同毫秒重复报告","独立逻辑单调序列和21bit传输时间戳，按钮不污染"),
181:("直接触控满八槽时不能在抬指帧复用","TouchNative.h::nativeUpdate","255种旧满槽离开掩码并同帧引入新ID，下一帧重新准入","独立逐槽保留期与up/full/down计数"),
182:("直接触控任一跟踪手指变掌后全槽取消","TouchNative.h::nativeUpdate","1–8指的各个跟踪槽变掌；再试新按、全抬、新按","两帧取消/释放位图及阻塞需空帧解除"),
183:("直接触控普通抬指保留最后坐标且只发一次","TouchNative.h::nativeUpdate,nativeCancel,nativeIdle","1–8指的所有留下组合，再全抬和取消","逐槽Valid位及原坐标字节，空闲不造幽灵报告"),
184:("轴变换INT32_MIN负号饱和","SensorsFixed.c::sfx_axes_apply","全部6排列×8符号×3种INT32_MIN轴位置","64位精确数学取负并限制到int32，R95曾明确排除饱和"),
185:("传感器采样率正有限分类全指数","SensorsFixed.c::sfx_positive","全部256指数×5尾数代表×两符号，含非规格数和NaN","宿主IEEE float isfinite/正数判断及相邻值单调"),
186:("传感器多组轴配置末尾错误原子性","SensorsFixed.c::sfx_axes_parse","8种初始映射×8种第三组坏语法，前两组有效","三份原始字节快照，拒绝后全部不变"),
187:("传感器浮点日志缩放及缓冲截断联合","SensorsFixed.c::sfx_milli,SensorsText.h::snt_km","10个正常及饱和样本×32种输出容量，负零附近与两端哨兵","long double四舍五入、snprintf独立文字参照和哨兵"),
188:("电池循环次数在连续缺测中的保留","PowerValues.h::PackCycles::update","全部256种八次采样的可用性掩码，含0与高计数","最后一个有值样本账本，无值不改"),
189:("USB PD只读菜单压缩索引与混杂PDO","PowerValues.h::decodeUsbHvcMenu","512种七个PDO排列×七种选定索引，含零功率及未支持类型","各PDO单位按独立预期数组，RDO一基对象转压缩零基索引"),
190:("弱源告警锁存与真正恢复充电后重新计时","PowerValues.h::reserve","4种低电量×3时基×3空闲期；告警→电流归零→充电→再次放电","独立时间状态机、告警保持、充电重置及剩余时间视图"),
}
FILES = {
    **{i: [KEY / n for n in ("BleReports.h","BleContacts.h","KeyState.h","PogoProtocol.h","PogoContacts.h","TrackpadMT.h","TrackpadFeatures.h","ErhaiKeyboard.cpp")] + [BOARD, KEY/"board-header.py"] for i in range(171,181)},
    **{i: [TOUCH/n for n in ("TouchNative.h","TouchScreenHid.h","Nt36536.cpp","board-header.py")] + [BOARD] for i in range(181,184)},
    **{i: [SENS/n for n in ("SensorsFixed.h","SensorsFixed.c","SensorsText.h","SensorsStream.c")] for i in range(184,188)},
}

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--stage",type=Path,required=True)
    ap.add_argument("--out",type=Path,required=True)
    ap.add_argument("--inputs",type=Path,required=True)
    a = ap.parse_args()
    stage, out, inputs = a.stage.resolve(),a.out.resolve(),a.inputs.resolve()
    if out.exists() or out.is_relative_to(ROOT): ap.error("new output directory outside repo required")
    if not inputs.is_dir(): ap.error("fixed input root required")
    power = stage/"power/candidate"
    power_header=power/"PowerValues.h"
    if not power_header.is_file(): ap.error("actual FC power candidate stage required")
    out.mkdir(parents=True)
    commands=[]
    def run(cmd, log):
        commands.append(list(map(str,cmd)))
        p=subprocess.run(cmd,text=True,capture_output=True,env=env,timeout=180)
        path=out/log
        path.write_text(p.stdout+p.stderr)
        return p
    env=dict(os.environ,ASAN_OPTIONS="detect_leaks=0:halt_on_error=1",UBSAN_OPTIONS="halt_on_error=1")
    cc=os.environ.get("Y700_HOST_CC","gcc")
    cxx=os.environ.get("Y700_HOST_CXX","g++")
    flags=["-Wall","-Wextra","-Werror","-O1","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all"]
    if sys.platform.startswith("linux"):flags += ["-fno-pie"]
    for gen, header in [(KEY/"board-header.py","KeyboardBoard.h"),(TOUCH/"board-header.py","TouchBoard.h")]:
        p=run([sys.executable,"-B",str(gen),str(BOARD),str(out/header)],header+".log")
        if p.returncode: raise SystemExit(p.stderr)
    obj=out/"SensorsFixed.o"
    p=run([cc,"-std=c11",*flags,"-c",str(SENS/"SensorsFixed.c"),"-o",str(obj)],"compile-c.log")
    if p.returncode: raise SystemExit(p.stderr)
    exe=out/"probe"
    includes=[KEY,TOUCH,SENS,power,out]
    p=run([cxx,"-std=c++20",*flags,*(["-no-pie"] if sys.platform.startswith("linux") else []),*[f"-I{x}" for x in includes],str(HERE/"probe.cpp"),str(obj),"-o",str(exe)],"compile-cxx.log")
    if p.returncode: raise SystemExit(p.stderr)
    rows=[]
    for i,(title,source,cases,oracle) in ROUNDS.items():
        p=run([str(exe),str(i)],str(i)+".log")
        m=re.search(r"^round=(\d+) checks=(\d+) mismatches=(\d+)$",p.stdout,re.M)
        if not m or int(m[1])!=i or p.stderr or p.returncode not in (0,2) or (p.returncode==0)!=(int(m[3])==0):
            status="BLOCKED"; count=bad=0
        else:
            count,bad=int(m[2]),int(m[3]);status="PASS" if not bad else "FAIL"
        files=FILES.get(i,[power_header,power/"PowerSource.cpp"])
        if i<=180:files=files+[out/"KeyboardBoard.h"]
        if 181<=i<=183:files=files+[out/"TouchBoard.h"]
        row=dict(id=i,title=title,source=source,cases=cases,oracle=oracle,checks=count,mismatches=bad,status=status,exit=p.returncode,
                 source_sha256={str(f.relative_to(ROOT)) if f.is_relative_to(ROOT) else "stage/"+str(f.relative_to(stage)) if f.is_relative_to(stage) else "generated/"+f.name:sha(f) for f in files if f.is_file()},
                 log_sha256=sha(out/(str(i)+".log")),limits="普通公开生产源代码宿主语义；非实际HID、传感器、USB或电池设备；未做target连接。")
        rows.append(row)
        print(f"R{i}: {status}, {count} checks, {bad} mismatches",flush=True)
    result=dict(rounds=rows,commands=commands,probe_sha256=sha(HERE/"probe.cpp"),cc=subprocess.check_output([cc,"--version"],text=True).splitlines()[0],
                cxx=subprocess.check_output([cxx,"--version"],text=True).splitlines()[0],flags=flags,
                logs={f.name:sha(f) for f in out.glob("*.log")})
    (out/"result.json").write_text(json.dumps(result,ensure_ascii=False,indent=2)+"\n")
    return int(any(r["status"]!="PASS" for r in rows))
if __name__=="__main__":sys.exit(main())
