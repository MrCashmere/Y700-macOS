#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""R51–R70: ordinary FC radio reporting and portable state; never open a network or device."""
from pathlib import Path
import argparse
import hashlib
import json
import os
import subprocess as sp
import sys

HERE=Path(__file__).resolve().parent
WDEV='wifi-scan/wifi/y700-macos'
WIFI=WDEV+'/drivers/soc/wifi/Sm8750Wifi/'
BT='bluetooth/source/y700-macos/drivers/soc/bluetooth/'
PINS={
 WIFI+'WifiHtVht.h':'631a58eb668b8af759c5e0cec32cb38730fd3a5775a3488e99a2615db2eaaaef',
 WIFI+'WifiHw.h':'4b0d159bcbdc9a8c0399ce146bce5d1069f807f16716bb55edc450605e316944',
 WIFI+'WifiWmi.h':'53099fd2ca384c7afb10c71512a3780261da4744d51273e0d3236ed6aa99f986',
 WIFI+'WifiAssoc.h':'b8422e7dd4b6a54d09b464f44e2970d660062cd629257d07c2602111bc71451c',
 WIFI+'WifiAssocSnapshot.h':'3d8ad8f40e4703511e52cdf4ce11014e7d20b674fb766895ec04a5908d74b05d',
 WIFI+'WifiHe.h':'5b2021c63982903e3ff7836195adb29a43033f0388eff38b8e3d98b342ef3de8',
 WIFI+'WifiDot11.h':'6639b0dc8d7cfd1c47f4ad07245bcaee90ff4d46bebd85039a6ec85ea7a385e1',
 WDEV+'/drivers/soc/wifi/board-header.py':'f34026d98952c67f50464fc596f78376df7976b0fcb5167a09b8e47313a6be7e',
 WDEV+'/boards/erhai/board.toml':'07dbbb46b85e671764dd8dcceaee426c1e38a13516d74bcd54897dbe2086348c',
 BT+'HciH4.h':'f2be2490f418c22c4e6d2b6a7e32f259c3987c3dca4543d45e67e2982b1c93ee',
 BT+'ErhaiBtHciShim.h':'05885f7a8ceaec9aa19476501a074bfe536a736859c10f36a5fd994da28582d7',
 BT+'LeScanPolicy.h':'d0c8a02d660454b81f5a6f71473f88c99dadb51a837959b872d43f1264bd1146',
 BT+'Sm8750BtTtyState.h':'488e84f4f3e3a5e259f38bcea0270f02a2ee3c50b96f74fe863ea919060bcddb',
}
# Title, intent, actual population, independent oracle, primary source paths, and scope.
META={
51:('Wi-Fi 传统速率会否随列表顺序漂移','同一传统 BSS 的报告上限不应因 Supported/Extended Rate 的顺序变化而变低；能力成员选择器并非数据速率。',
    '24 种合法排列；固定 CCK/成员选择器/空列表；两频段合法 rate vocabulary 与关联 offer 上限对比。',
    '真实旧生成头、真实候选头，以排序无关的最大可用速率、独立关联 offer 和兜底值对照。',[WIFI+'WifiHtVht.h',WIFI+'WifiDot11.h',WIFI+'WifiWmi.h'],
    '仅报告的 Mb/s 整数上限；不是无线吞吐或实际协商验证。'),
52:('HE 宽频空间流与报表速率','160 MHz 采用 wideNss 与独立宽频 MCS，不得错用窄频空间流。',
    '20/40/80/160 MHz × 1/2 NSS × 3×3 对端收发速率代码。',
    '独立 HE tone 数及 MCS7/9/11 符号速率整数算式，0.8us GI。',[WIFI+'WifiHtVht.h',WIFI+'WifiHe.h'],
    '只测试合法合成 capability 与算术，无真实链路、速率自适应或实际 PHY。'),
53:('HE MCS 空间流前缀','不允许跳过未支持的空间流，也不得超过硬件链数。',
    '0..65535 步长17 的 MCS map × 0..8 链。',
    '从全不支持位图开始，逐流降位并在首个缺口停止。',[WIFI+'WifiHe.h'],'只测试能力映射。'),
54:('HE/VHT 主80 MHz中心几何','两种连续160 MHz beacon 表达必须定位同一主80 MHz；普通80 MHz 只接受真实组成中心。',
    '两组160 MHz中心 × 八个20 MHz主信道，传统与现代编码；6组80 MHz中心 × 21个偏移。',
    '20 MHz 四子信道的±10/30 MHz几何，160 MHz两个80 MHz中心相差80 MHz。',[WIFI+'WifiHe.h'],'不表示监管许可、RF工作或可接入任意信道。'),
55:('VHT 广告能力取舍','将固件报告映射到本实现支持的位，保留已有接收特性且不暴露未支持的发射特性。',
    '4096 个确定的32位能力样本及缺省0。',
    '独立保留掩码，对保留 MPDU 代码和接收 STBC 作规范化。',[WIFI+'WifiHtVht.h'],'仅能力字段映射。'),
56:('Wi-Fi 空白扫描不清空缓存','无有效帧并不证明原有网络消失。',
    '先记录两个 BSS，128 个空扫描轮次，再加入一个可见网络。',
    '无帧查看 count/roundFrames；首次有观测才按年龄淘汰。',[WIFI+'WifiWmi.h'],'只测试缓存规则，无无线覆盖判断。'),
57:('Wi-Fi 缓存保留已连接网络','已连接网络受保护，未连接且 suspect 的过期阈值更短。',
    'keep 阈值2..5、三个已连接候选、三个 suspect 候选、逐轮老化。',
    '按 ID 集合维护独立成员与 age，逐轮核对 count 和保护项。',[WIFI+'WifiWmi.h'],'不发起连接、重连或网络扫描。'),
58:('Wi-Fi 满容量淘汰次序','先保旧连接；其余优先替换旧条目，同一轮不以较弱新观测替换较强条目。',
    '容量2、keep on/off、两个老化模式和同轮、4个新候选强度。',
    '独立选 victim 及严格信号/年龄比较；查计数和成员。',[WIFI+'WifiWmi.h'],'仅合成 BSS 缓存。'),
59:('HE PPE IE 布局','80/160 MHz capability 的 PPE 位段不得错位或覆盖输出尾标。',
    '2种带宽、4种 NSS 前缀、15种 RU mask，生成合法 IE 后解析。',
    '独立 RU 数与 length 算式、固定 little endian MCS 偏移、尾标和解析结果。',[WIFI+'WifiHe.h'],'不测试硬件 PPE 时序。'),
60:('Wi-Fi 隐藏名合并与改名','同 BSSID 的隐藏 beacon 不应覆盖已显示的名称，显式改名应更新整条 cache 元信息。',
    'SSID 长度1..32、空/全零隐藏、beacon/probe/弱观测、显式改名。',
    '按事件比较独立期望 SSID、强度、beacon/probe 次数及表长。',[WIFI+'WifiWmi.h'],'所有标识为本地构造，不关联真实网络。'),
61:('Bluetooth H4 ACL 编码长度与对齐','完整 payload 与 handle/flags 必须按小端组成，短容量拒绝且不写。',
    '5 handle、5 flags、6种普通 payload长度直到2064。',
    '独立拼接 wire 字节、缓冲区末端哨兵、短容量保持原值。',[BT+'HciH4.h'],'无 UART/RF/实机蓝牙。'),
62:('Bluetooth H4 混合包类型及 IBS','切换五类普通 H4 类型的头长度，包内 IBS 字节必须保留普通数据。',
    '混合 command/ACL/SCO/event/ISO/独立 IBS，穷举交替两种 chunk 切分。',
    '固定完整 packet 列表与事件数/字节计数。',[BT+'HciH4.h'],'仅主机字节流。'),
63:('Bluetooth H4 断开后清空半包','显式 reset 丢弃旧 session 的不完整帧，同时保留累计计数。',
    '所有 ACL 半包前缀 × 下一合法事件各个分片尺寸。',
    '只允许新事件出现；比较 packet/bytes/idle 的独立值。',[BT+'HciH4.h'],'无真实连接/控制器重置。'),
64:('Bluetooth HCI 命令状态/完成字段','普通完成和状态 event 的 credit/opcode/status 字段不得错位。',
    '5普通命令、4 credit、3 status、3返回参数长度。',
    '独立构造标准事件头及返回段，核对字节指针和类型判定。',[BT+'HciH4.h'],'仅合成事件，不执行命令。'),
65:('Bluetooth TTY 读缓冲与关闭语义','已有缓冲在终止边界可读；空缓冲区分等待、待启动、终止错误。',
    '开/关、closing、五种 boot、blocking/nonblocking、四个 rx_len。',
    '按优先级独立状态表核对 READY/BLOCK/ERR 与 errno。',[BT+'Sm8750BtTtyState.h'],'仅状态机，不访问节点或真实线程。'),
66:('Bluetooth TTY 写容量与等待','软件写入只在整次请求放得下且启动完成时 ready；其余按阻塞或终止错误返回。',
    '开/关、closing、三种 boot、blocking/nonblocking、容量 1/64/1024、合法已占用和请求量。',
    '使用 64 位加法的独立容量判定与错误状态表。',[BT+'Sm8750BtTtyState.h'],'没有实际 TTY 写入或阻塞计时。'),
67:('Bluetooth TTY readiness 与错误唤醒一致性','select readiness 应和阻塞一步的能读/能写/终止返回保持一致，pending 启动不假唤醒。',
    '开/关、closing、5 boot、3接收尺寸、4发送占用、读/写判定。',
    '跨函数关系：select ready 等价于 read_step/write_step(need=1) 不再阻塞。',[BT+'Sm8750BtTtyState.h'],'关系验证不是系统级 select 调用。'),
68:('Bluetooth 回复环形队列','反复回绕/部分 drain 时 FIFO 顺序不变，不够容量的整个 enqueue 必须保持原队列。',
    '4种发送步长×4种接收 quota，各320 次确定状态操作。',
    '独立无界 vector/已交付前缀账本，检查每批数据与队列长度。',[BT+'ErhaiBtHciShim.h'],'不触及设备、并发或 UART。'),
69:('Bluetooth LE 扫描窗口长度转换','普通 SRS 扫描参数下的最小 interval/window、裁剪与最终使能须保持正确。',
    '7 interval×6 window×4 dup code×初始 active on/off。',
    '独立最小/窗口关系、wire little endian、disable→params→enable 的合成完成顺序。',[BT+'ErhaiBtHciShim.h'],'仅命令转换与本地状态，不实际扫描。'),
70:('Bluetooth LE 转换中无关事件与拒绝','短读下无关完成事件可原样转交，任一阶段明确拒绝则停止后续并只回复一次。',
    '初始活动/非活动，所有可达拒绝阶段，delivery limit1..7。',
    '固定无关 event、合成拒绝、期望 active 和唯一回执。',[BT+'ErhaiBtHciShim.h'],'本地传输状态，不执行控制器指令。'),
}
def digest(path):return hashlib.sha256(path.read_bytes()).hexdigest()
def pin(stage):
    for rel,want in PINS.items():
        p=stage/rel
        if p.resolve()!=p or digest(p)!=want:
            raise ValueError('ordinary radio source mismatch: '+rel)
def execute(exe,n):
    p=sp.run([exe,str(n)],env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0:halt_on_error=1',UBSAN_OPTIONS='halt_on_error=1'),
              text=True,capture_output=True,timeout=90)
    if p.returncode not in (0,2) or any(not line.startswith('comparison failed line ') for line in p.stderr.splitlines()):
        raise RuntimeError(f'round {n} exited {p.returncode}: {p.stderr}')
    v=json.loads(p.stdout)
    if v['checks']<=0 or (p.returncode==2)!=(v['mismatches']>0):
        raise RuntimeError(f'inconsistent round {n} receipt')
    return dict(v,exit=p.returncode,stderr=p.stderr.splitlines())
def run(stage:Path,work:Path)->dict:
    stage=Path(stage).resolve();work=Path(work).resolve()
    if work.is_relative_to(stage) or work.is_relative_to(HERE.parents[2]):
        raise ValueError('host scratch required outside both trees')
    work.mkdir(parents=True,exist_ok=True)
    obj=work/'radio-host';obj.mkdir()
    pin(stage)
    board=obj/'ErhaiWifiBoard.h'
    sp.run([sys.executable,'-B',stage/WDEV/'drivers/soc/wifi/board-header.py',
            stage/WDEV/'boards/erhai/board.toml',board],check=True)
    board_sha=digest(board)
    if board_sha!='d7fdbad7a5f5ae698d4fc7f02c9c70a10ee25e37fe7427b5e287b6ffc7a1cd47':
        raise ValueError('generated FC board header differs')
    flags=['-std=c++20','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all']
    if sys.platform.startswith('linux'):flags+=['-no-pie','-fno-pie']
    cxx=os.environ.get('Y700_HOST_CXX',os.environ.get('CXX','c++'))
    ver=sp.check_output([cxx,'--version'],text=True).splitlines()[0]
    out={}
    for start,end,includes in [(51,60,WIFI),(61,70,BT)]:
        probe=HERE/f'radio{start}_{end}.cpp';exe=obj/probe.stem;deps=obj/(probe.stem+'.d')
        sp.run([cxx,*flags,'-MMD','-MF',deps,'-I',obj,'-I',stage/includes,probe,'-o',exe],check=True)
        # Check actual dependency graph, not just the translation units' named
        # primary input. Compiler's makefile continuation escapes are removed.
        dependencies=deps.read_text().replace(chr(92)+'\n',' ').split(':',1)[1].split()
        bound={}
        for dep in map(Path,dependencies):
            if dep==probe:continue
            if dep==board:bound['generated/ErhaiWifiBoard.h']=board_sha;continue
            rel=dep.relative_to(stage).as_posix()
            if rel not in PINS or digest(dep)!=PINS[rel]:raise ValueError('unbound radio dependency: '+rel)
            bound[rel]=PINS[rel]
        for n in range(start,end+1):
            name,purpose,inputs,comparison,primary,limits=META[n]
            v=execute(exe,n)
            row={'title_zh':name,'purpose':purpose,'input':inputs,'source_files':{k:PINS[k] for k in primary},
                'transitive_dependencies':bound,'test_source':probe.name,'test_sha256':digest(probe),
                'checks':v['checks'],'mismatches':v['mismatches'],'candidate':v,
                'status':'PASS' if v['exit']==0 else 'FAIL',
                'comparison_type':'independent_reference_or_invariant','comparison_result':comparison,
                'limits':limits,'compile_flags':flags,'runtime_flags':{'ASAN_OPTIONS':'detect_leaks=0:halt_on_error=1','UBSAN_OPTIONS':'halt_on_error=1'},
                'compiler':ver}
            if n==51:
                pre=json.loads((stage/'wifi/verification.json').read_text())
                diff=pre['legacy_phy_report']
                if (pre['input_digests']['WifiHtVht.h']!='15718c881f181977d72666be0500c4ab2ed8501983402143bbddebd0223a446d'
                     or pre['output_digests']['WifiHtVht.h']!=PINS[WIFI+'WifiHtVht.h']
                     or diff['before']['checks']!=v['checks'] or diff['after']!={k:v[k] for k in ('checks','mismatches')}
                     or diff['before']['mismatches']<=0):
                    raise ValueError('missing authentic R51 historical comparison')
                old=stage/'wifi'/diff['historical_fixture']
                if old.resolve()!=old or digest(old)!=pre['input_digests']['WifiHtVht.h']:
                    raise ValueError('R51 historical fixture bytes differ')
                row['comparison_type']='actual_historical_source_differential'
                row['comparison_result']={'oracle':comparison,'before':diff['before'],'after':diff['after'],
                  'preimage_sha256':digest(old),'postimage_sha256':PINS[WIFI+'WifiHtVht.h'],
                  'upstream_lane_receipt_sha256':digest(stage/'wifi/verification.json')}
            out[str(n)]=row
            print(f"R{n} {row['status']} {v['checks']} checks, {v['mismatches']} mismatches",flush=True)
    if set(out)!=set(map(str,range(51,71))):raise RuntimeError('missing radio rounds')
    if any(row['status']!='PASS' for row in out.values()):
        raise RuntimeError('FC radio replay mismatch: '+str({k:r['mismatches'] for k,r in out.items() if r['status']!='PASS'}))
    return out

if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('--stage',type=Path,required=True);ap.add_argument('--out',type=Path,required=True)
    a=ap.parse_args()
    if a.out.is_symlink() or a.out.exists():ap.error('new external output required')
    a.out.mkdir(parents=True)
    data=run(a.stage,a.out)
    (a.out/'verification.json').write_text(json.dumps(data,indent=2,ensure_ascii=False)+'\n')
