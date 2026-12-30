#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""R191-210: ordinary portable queue ownership and USB serialization; no device or network access."""
import argparse, hashlib, json, os, shlex, subprocess as sp, sys
from pathlib import Path
HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[3]
WIFI='wifi-scan/wifi/y700-macos/drivers/soc/wifi/Sm8750Wifi'
WBASE='wifi-scan/wifi/y700-macos'
USB='y700-macos/drivers/soc/usb/Sm8750Dwc3'
META=[
('Wi-Fi 普通队列保留数据容量','WifiNet.h:netOffer/netDataCapacity','0/1/2/3/4/7/32/512 个软件槽，达到普通容量后尝试新增；下一次复制调用必须为零。','独立容量表、发布次数与环总量'),
('Wi-Fi 复制失败的发布原子性','WifiNet.h:netOffer','3/4/8/17 槽，每个位置历经两圈，保留已有数据时复制返回失败再重试。','发布指针、占用、已入计数保持不变；重试内容与独立生成字节匹配'),
('Wi-Fi 流量回压恢复低水位','WifiNet.h:netQueueResume','2–40槽满后失败重试，逐项退队经过低水位，重复恢复。','按可用容量的一半独立预测一次恢复边沿，逐步核对 stalled'),
('Wi-Fi 普通帧拒绝优先级','WifiNet.h:netOffer','4个槽位规模、开启/关闭、6种长度（最小值前后与最大值边界）。','独立真值表判断 down/badFrame/full/queued，验证回调调用和统计次数'),
('Wi-Fi FIFO 混合发送与丢弃计数','WifiNet.h:netOffer/netQueuePop','5种容量各2200步固定种子，混合普通入队/成功与失败退队。','独立 deque 维护普通帧数据、次序、最大占用与累积计数'),
('Wi-Fi 队列单待项唤醒边界','WifiNet.h:netQueueWake','5种容量，每种16次空→逐步增至最多12项→逐步归空。','仅单待项时返回真；入队、退队两方向覆盖，反复绕回'),
('Wi-Fi 有界 drain 停止顺序','WifiNet.h:netDrain','0–32预算与0–33停止位置，empty/blocked 两种末项。','调用数=min(预算,停止位+1)；终止依据为第一停止项或耗尽预算'),
('Wi-Fi 接收批次获取失败后重试','WifiNet.h:NetRxBatch','0–31次 acquire 拒绝后连续5次成功；作用域退出。','获取失败没有 deliver/flush；成功只取一次持有并恰有一次释放'),
('Wi-Fi 接收批次全失败与释放','WifiNet.h:NetRxBatch','1–32 次 deliver 返回失败后显式 flush 两次，再开始成功批次。','第一次释放报告无帧且只发生一次；第二成功批次作用域退出时报告有帧'),
('Wi-Fi 清队列保留历史统计','WifiNet.h:netQueueClear','4种槽位、所有可退队数量；触发 stall 后连续clear和再次入队。','剩余帧才记 dropped，原 sent/full/highWater不变；stall归零，普通CSUM掩码保留'),
('USB NCM 字节环真实32位游标绕回','Ncm.h:FrameRing','32/64/256/1024字节环，三个接近UINT32_MAX起点，各1200步混合读写。','独立deque与实际字节占用，逐步核对空闲、帧数、peek及内容'),
('USB NCM 跨末尾第二片复制失败','Ncm.h:FrameRing::putWith','3种环长与11种切分；保留旧帧，新16字节帧第二段复制拒绝，随后重试。','旧已发布 head/frames 完全不变，旧帧及重试内容完整'),
('USB NCM 接收容量不足不消耗帧','Ncm.h:FrameRing::get','1–260字节帧 × 3种环起点，目标少1字节再重试。','不足时整个输出缓冲哨兵不动、帧仍在队列；足量复制保持尾部哨兵'),
('USB NCM 字节环精确容量','Ncm.h:FrameRing::fits','16/128/65536/131072 字节容量，长度含0、65535/65536边界及满环。','使用64位独立空间算式，长度上限及2字节头计入占用'),
('USB NTB16 写入余量与填充','Ncm.h:NtbWriter','2048–2112容量逐字节、16种初始帧大小、混合递增长度，遍历4字节对齐余数。','独立上取整/长度预算/索引表，窗口内对齐空位为0，尾部哨兵'),
('USB NTB16 新批次复用 writer','Ncm.h:NtbWriter::begin/finish','旧块1–32个数据项、5个新块单帧长度，重复使用 writer 并换容量。','新偏移从12开始；新NDP仅一项和零终止，记录旧序号不泄漏'),
('USB 配置描述符接口与端点唯一性','UsbDescriptors.h:configDescriptor','1–3普通端口、两种速度、附加网络开关、两种配置类型。','按接口/alternate独立解码端点数，唯一地址及512/64字节速度和尾哨兵'),
('USB 字符串描述符截断','UsbDescriptors.h:stringDescriptor','索引0–10，容量0–64，每种检查UTF-16LE、语言表及不存在索引。','独立UTF-16LE生成字节、精确前缀与尾哨兵'),
('USB 配置描述符有限缓冲区前缀','UsbDescriptors.h:configDescriptor','1–3端口、两种 speed、网络开关；4字节直到完整长度+1。','与完整序列的逐字节前缀比较，容量尾哨兵（仅检查有完整长度字段的缓冲区）。'),
('USB NTB16 参数序列小端布局','Ncm.h:ntbParameters','5种输入容量与5种输出容量，独立变化。','字节布局固定28字节，独立小端容量序列，尾部哨兵'),
]
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def main():
 p=argparse.ArgumentParser(description=__doc__);p.add_argument('--stage',required=True,type=Path);p.add_argument('--out',required=True,type=Path);p.add_argument('--inputs',required=True,type=Path)
 a=p.parse_args();stage=a.stage.resolve();out=a.out.resolve()
 if out.exists() or a.out.is_symlink() or out.is_relative_to(ROOT) or out.is_relative_to(stage) or out.is_relative_to(a.inputs.resolve()):p.error('new external output directory required')
 out.mkdir(parents=True)
 rootwifi=stage/WIFI;rootusb=ROOT/USB
 if not rootwifi.is_dir():raise ValueError('FC generated Wi-Fi stage required')
 board=out/'ErhaiWifiBoard.h'
 boardcmd=[sys.executable,'-B',str(stage/WBASE/'drivers/soc/wifi/board-header.py'),str(stage/WBASE/'boards/erhai/board.toml'),str(board)]
 sp.run(boardcmd,check=True)
 compiler=os.environ.get('Y700_HOST_CXX',os.environ.get('CXX','c++'))
 flags=['-std=c++20','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all']
 if sys.platform.startswith('linux'):flags+=['-fno-pie','-no-pie']
 dep=out/'probe.d';exe=out/'probe';src=HERE/'probe.cpp'
 cmd=[compiler,*flags,'-MMD','-MF',str(dep),'-I',str(out),'-I',str(rootwifi),'-I',str(rootusb),str(src),'-o',str(exe)]
 env={**os.environ,'ASAN_OPTIONS':'detect_leaks=0:halt_on_error=1','UBSAN_OPTIONS':'halt_on_error=1'}
 c=sp.run(cmd,env=env,text=True,capture_output=True,timeout=120)
 (out/'compile.log').write_text(shlex.join(cmd)+'\n'+c.stdout+c.stderr)
 if c.returncode:raise RuntimeError('compilation failed; see compile.log')
 source={}
 for q in dep.read_text().replace('\\\n',' ').split(':',1)[1].split():
  f=Path(q).resolve()
  if f.is_relative_to(stage):key='stage/'+f.relative_to(stage).as_posix()
  elif f.is_relative_to(ROOT):key='repo/'+f.relative_to(ROOT).as_posix()
  elif f==board:key='generated/'+f.name
  else:raise ValueError('unexpected compiler input: '+str(f))
  source[key]=sha(f)
 for q in (stage/WBASE/'drivers/soc/wifi/board-header.py',stage/WBASE/'boards/erhai/board.toml'):
  source['stage/'+q.relative_to(stage).as_posix()]=sha(q)
 rows=[]
 result={'scope':'Real generated FC WifiNet portable software queue; downstream ordinary USB NCM/descriptor source at current checkout; CPU-only malloc-backed buffers, no device/kernel/RF/USB/hardware/throughput claims.',
         'compiler':sp.check_output([compiler,'--version'],text=True).splitlines()[0],'flags':flags,'source_digests':source,
         'sanitizers':{'ASAN_OPTIONS':env['ASAN_OPTIONS'],'UBSAN_OPTIONS':env['UBSAN_OPTIONS']},'rounds':rows}
 for id,(title,symbol,cases,oracle) in enumerate(META,191):
  proc=sp.run([str(exe),str(id)],env=env,text=True,capture_output=True,timeout=60)
  path=out/f'R{id}.log';path.write_text(proc.stdout+proc.stderr)
  obs=json.loads(proc.stdout)
  if obs['checks']<=0 or proc.returncode!=(2 if obs['mismatches'] else 0) or any(not line.startswith('mismatch line ') for line in proc.stderr.splitlines()):raise RuntimeError(f'abnormal execution R{id}')
  pathkey=('stage/'+WIFI+'/' if id<=200 else 'repo/'+USB+'/')+symbol.split(':',1)[0]
  row=dict(id=id,title=title,source=pathkey+':'+symbol.split(':',1)[1],source_sha256=source[pathkey],cases=cases,oracle=oracle,**obs,status='FAIL' if obs['mismatches'] else 'PASS',log_sha256=sha(path))
  rows.append(row);print(f"R{id}: {row['status']} checks={row['checks']} mismatches={row['mismatches']}",flush=True)
  (out/'result.json').write_text(json.dumps(result,ensure_ascii=False,indent=2)+'\n')
 return int(any(r['status']!='PASS' for r in rows))*2
if __name__=='__main__':sys.exit(main())
