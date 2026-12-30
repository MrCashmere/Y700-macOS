#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Run 20 new FC8 userspace behavioral checks, not target linking or hardware testing."""
import argparse, hashlib, json, os, re, subprocess, sys, tarfile, io
from pathlib import Path
HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[3]
GRAPHICS='39d81f482b9b9487c342f113470ca6cd59a47a90'
COHORT='1742d13b3c60e24b8de0e1f117b74b914a2fe15b'
MESA='410402205e4a54f6b596f30afbfa48903b2a574b'
META=[
('共享事件已经达到的回调必须同步调用','driver/Notifications.h::add','5组已达事件值（零、32位边界、64位上限）与所有不高于其的阈值','调用者线程身份、回调已执行、无线程生成'),
('共享事件分配 alarm 失败不得保留请求','driver/Notifications.h::add/placeFor','连续1–12次 alarm 分配失败后一次成功','失败回调未执行、无工作线程；后续确切成功一次'),
('同值通知各自执行并保持注册顺序','driver/Notifications.h::run','同一阈值的2、9、64、257个监听者','等值 multimap 插入顺序；阈值前无回调，阈值后各一次'),
('同一事件多生产者同时注册','driver/Notifications.h::add/run','2/4/8个主机线程同时为相同事件注册64个逐级阈值；逐级推进','集合账本每级恰为应到达的各生产者 ID，无重复'),
('通知回调可再注册未来通知','driver/Notifications.h::run/add','2、4、16步回调内部向同事件注册下一值','独立整数次序与注册成功账本；回调没有锁死'),
('刚进入 kernel wait 前已达事件不会丢失','driver/Notifications.h::run','24次确定暂停在 fake kernel wait 入口；此时完成事件再释放','暂停时无回调，解除后只回调原 ID 一次'),
('通知持有对象仅在回调之后释放','driver/Notifications.h::run','16个 weak_ptr 探针，注册后释放调用方自己的引用','通知前对象存活，回调读到 ID，回调后引用释放'),
('不同 sleeper 的回调不彼此阻塞','driver/Notifications.h::placeFor/run','12次一号 sleeper 第一回调受控阻塞；3个不同事件超过 fake kernel 两点容量','第二 sleeper 仍先完成独立事件；释放后第一组其余回调可达'),
('追加更晚监听不必再次唤醒 kernel','driver/Notifications.h::add','睡眠明确开始后追加2/9/64组逐增阈值','alarm ring 计数不增长；目标达到后逐值有序交付'),
('事件失去外部引用后仍保持通知所有权','driver/Notifications.h::run/add','12例注册事件后释放调用方引用，临时恢复引用推进后再释放','待处理期间强引用存在，回调后 weak_ptr 失效，ID 未丢'),
('最前部零值命令无需等未来完成','driver/Retirement.h::push/finishDone','1/2/4/8/16/32/64个未提交命令先于一个值1的工作','值0时仅清理前序未提交项，值1后最后项才完成'),
('已完成时间线必须等发布工作','driver/Retirement.h::wait','工作1/3/16之前时间线已经完成；等待线程先进入，迟后发布','未发布时等待不能返回，发布完成后等待及对应回调完成'),
('时间线提前全部完成时 wait 只清理调用者所需前缀','driver/Retirement.h::push/wait','128种7命令提交/拒绝组合，分3批发布，时间线事先升到终值，再逐值等待','独立自增有效序号账本：即使后来工作已完成，较早值的 wait 也只清理到自己的值；覆盖旧R80未测 wait 上界'),
('并发清理线程不可重复调用已完成命令','driver/Retirement.h::finishDone','2/8/64个已完成命令，8个线程 barrier 并发清理','完整每个ID恰一次、按提交顺序'),
('完成回调内部可发布下一批工作','driver/Retirement.h::finishDone/push','2/8/64步回调链，时间线预先达到终值','回调嵌套发布与外部清理不死锁，严格顺序'),
('后续完成回调阻塞不妨碍更早等待者','driver/Retirement.h::wait','2/7/16个工作，最后一回调握有 finishing 锁；每个更早值独立线程等待','最后回调未释放之前全部更早调用者返回；最终工作各一次'),
('compute imageblock offset 与尺寸编码互不重叠','shader_abi.h::imageblockPlace','6组16对齐偏移至32752，7×7组合法宽高','按字段位置独立整数除余解码'),
('不同 shader stage 的 push constant 地址布局','shader_abi.h::recordAddressOffset/bufferTableOffset/pushConstantBytes','全部5种 Stage，直接与完整记录两种布局','固定独立布局表，64位地址、记录尾偏移边界'),
('8个颜色附件编码在24bit内彼此独立','shader_abi.h::CompileKey::setColorCode/colorCode','512组6种合法代码，每附件恰一次，顺序置换','独立三位字段算术及全部8项读回'),
('Sampler 相等的正负零必须具有相同哈希','backend/heap.cc::SamplerHash / shader_abi.h::SamplerState::operator==','64组正常 sampler 字段×3种 float LOD 位置，正负零；另核对其余有限非零输入及正零原hash；不包含 NaN','相等 key 必须 hash 一致且可按等价键在 unordered_map 找回槽；非负零原有 hash 必须不变'),
]
def sha(p): return hashlib.sha256(p.read_bytes()).hexdigest()
def run(args,**kw):return subprocess.run([str(x) for x in args],**kw)
def git(path,*args):return subprocess.check_output(['git','--no-replace-objects','-C',str(path),*args],env={**os.environ,'GIT_NO_LAZY_FETCH':'1','GIT_ALLOW_PROTOCOL':''})
def extract(body,pattern):
    v=re.findall(pattern,body,re.M|re.S)
    if len(v)!=1:raise ValueError('exact function extraction ambiguous: '+pattern)
    return v[0]
def compile_one(cxx,stage,out,mesa,heap):
    out.mkdir()
    # Exact pinned public include declarations, not an Apple SDK or a Vulkan runtime.
    with tarfile.open(fileobj=io.BytesIO(git(mesa,'archive',MESA,'--','include/vulkan','include/vk_video'))) as archive:
        archive.extractall(out,filter='data')
    xx=git(mesa,'show',MESA+':src/util/xxhash.h');(out/'xxhash.h').write_bytes(xx)
    mesa_src=git(mesa,'show',MESA+':src/util/hash_table.c').decode()
    hash_fn=extract(mesa_src,r'(^uint32_t\n_mesa_hash_data\(const void \*data, size_t size\)\n\{.*?^\})')
    h=extract(heap,r'(^size_t SamplerHash::operator\(\)\(const shader::SamplerState &state\) const \{.*?^\})')
    text='#define XXH_INLINE_ALL\n#include "xxhash.h"\n'+hash_fn+'\nstruct SamplerHash { size_t operator()(const shader::SamplerState &) const; };\n'+h+'\n'
    (out/'sampler.inc').write_text(text)
    flags=['-std=c++20','-O1','-Wall','-Wextra','-Werror','-Wno-missing-field-initializers','-fsanitize=address,undefined','-fno-sanitize-recover=all','-fno-pie','-no-pie','-pthread','-I',str(stage),'-I',str(out),'-I',str(out/'include')]
    cmd=[cxx,*flags,HERE/'probe.cpp','-o',out/'probe']
    with (out/'compile.log').open('w') as f:
        res=run(cmd,stdout=f,stderr=subprocess.STDOUT)
    if res.returncode:raise RuntimeError('compiler failed: '+str(out/'compile.log'))
    return {'flags':flags,'source_digest':sha(out/'sampler.inc'),'xxhash_digest':sha(out/'xxhash.h')}
def probe(out,id):
    env={**os.environ,'ASAN_OPTIONS':'detect_leaks=0:halt_on_error=1','UBSAN_OPTIONS':'halt_on_error=1'}
    try:r=run([out/'probe',id],env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=25)
    except subprocess.TimeoutExpired as exc:
        (out/f'R{id}.log').write_bytes(exc.stdout or b'');return dict(checks=0,mismatches=0,status='FAIL',reason='host probe exceeded 25-second deadline (not a pass or dependency blocker)')
    log=out/f'R{id}.log';log.write_bytes(r.stdout);m=re.fullmatch(rf'{id} ([0-9]+) ([0-9]+)\n',r.stdout.decode(errors='replace'))
    if not m:return dict(checks=0,mismatches=0,status='FAIL',reason='unexpected output or sanitizer/host failure',log_sha256=sha(log),returncode=r.returncode)
    checks,wrong=map(int,m.groups());status='PASS' if r.returncode==0 and checks and not wrong else 'FAIL'
    return dict(checks=checks,mismatches=wrong,status=status,log_sha256=sha(log),returncode=r.returncode)
def main():
    p=argparse.ArgumentParser();p.add_argument('--stage',type=Path,required=True);p.add_argument('--out',type=Path,required=True);p.add_argument('--inputs',type=Path,required=True);a=p.parse_args()
    stage=(a.stage/'fc8-user-driver').resolve();out=a.out.resolve();inputs=a.inputs.resolve()
    if out.exists() or a.out.is_symlink() or out.is_relative_to(ROOT) or out.is_relative_to(inputs) or out.is_relative_to(stage):raise ValueError('new external output directory required')
    if git(inputs/'graphics110','rev-parse','HEAD').decode().strip()!=GRAPHICS:raise ValueError('wrong graphics pin')
    deps={}
    for name in ['driver/Notifications.h','driver/Retirement.h','shader_abi.h','driver/States.mm']:
        if (stage/name).read_bytes()!=git(inputs/'graphics110','show',COHORT+':'+name):raise ValueError('unexpected FC8 header/caller: '+name)
        deps[name]=sha(stage/name)
    # Reuse actual generated FC8 heap code. No candidate implementation is transcribed into the test.
    old_heap=git(inputs/'graphics110','show',COHORT+':backend/heap.cc').decode();new_heap=(stage/'backend/heap.cc').read_text();deps['backend/heap.cc']=sha(stage/'backend/heap.cc')
    if hashlib.sha256(old_heap.encode()).hexdigest()!='95b63ed6981dce00f4df8675dd629fa97128cd5d5fdc4c3da5f1386224a0308c':raise ValueError('wrong historical heap preimage')
    if deps['backend/heap.cc'] not in {'95b63ed6981dce00f4df8675dd629fa97128cd5d5fdc4c3da5f1386224a0308c','4639ee6cc096212696bdd4e3fa2b13cc3dd0b6fff41e4dfd1395e2134aa0346d'}:raise ValueError('unrecognized materialized heap')
    if 'std::unordered_map<shader::SamplerState, Sampler, SamplerHash> samplers' not in git(inputs/'graphics110','show',COHORT+':backend/device.h').decode():raise ValueError('map type changed')
    out.mkdir();cxx=os.environ.get('Y700_HOST_CXX',os.environ.get('CXX','g++'))
    built=compile_one(cxx,stage,out/'candidate',inputs/'mesa',new_heap)
    baseline=compile_one(cxx,stage,out/'baseline',inputs/'mesa',old_heap)
    rows=[]
    for i,(title,source,cases,oracle) in enumerate(META,131):
        row={'id':i,'title':title,'source':source,'cases':cases,'oracle':oracle,**probe(out/'candidate',i)}
        if i==150:
            row['old_exact_replay']=probe(out/'baseline',i)
            if row['old_exact_replay']['checks']!=832 or row['old_exact_replay']['mismatches']!=384:raise ValueError('historical sampler differential absent')
        rows.append(row)
        if i==140:print('first ten GPU rounds:',[(r['id'],r['status']) for r in rows],flush=True)
    result={'rounds':rows,'generated_source_sha256':deps,'old_heap_sha256':hashlib.sha256(old_heap.encode()).hexdigest(),'scope':'FC8 generated source + Mesa fixed hash implementation; host C++20 CPU/fake kernel, no GPU/Metal/target/hardware. Leak detection disabled for upstream process-lifetime notifications workers.','candidate_compile':built,'baseline_compile':baseline,'graphics_pin':GRAPHICS,'cohort_pin':COHORT,'mesa_pin':MESA,'compiler':subprocess.check_output([cxx,'--version'],text=True).splitlines()[0]}
    (out/'result.json').write_text(json.dumps(result,ensure_ascii=False,sort_keys=True,indent=2)+'\n')
    for r in rows:print(r['id'],r['status'],r['checks'],r['mismatches'],r.get('old_exact_replay',''))
    return 0 if all(r['status']=='PASS' for r in rows) else 1
if __name__=='__main__':sys.exit(main())
