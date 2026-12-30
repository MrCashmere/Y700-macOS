#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""R71–R90: actual FC host headers, independent behavioral/ABI oracles, and one historical fix replay."""
import argparse, hashlib, json, os, subprocess as sp, sys
from pathlib import Path

HERE=Path(__file__).resolve().parent
UFS='storage/source/y700-macos/drivers/soc/ufs/'
FC='fc8-user-driver/'
OLD='9927ee0d7d4a05527afc1d7bd4e36ff1e9e41bdcb24d2a58bb49e892fecae9c6'
FIXED='0271f8da3a6a3303eec636428d611460f81be3dd480f8a942786734c9a1ff151'
HEADERS={
    UFS+'UfsAsyncQueue.h':{'07dd6066822d20a9ae20ea169b6b08780eea4893b95d248faa1111c69809ae20'},
    UFS+'UfsCpuQos.h':{'2caae831dd59828ede0d140f444e059fb1bbfe1b701c6e4015d9aa722555ef3f'},
    FC+'driver/MemorylessPool.h':{OLD,FIXED},
    FC+'driver/PipelineVariants.h':{'46478026af745132a1c41b5d193b09b5ebda12cce0670c30ad39acfd7a82da37'},
    FC+'driver/Retirement.h':{'d80c5daf1cbd634799107a3e20260861dc806be353102bd8db6a07575a60ca11'},
    FC+'shader_abi.h':{'8dc1f876544a8a1f8ebdd797eb4c9e22ef0210678874d245197a4fe775f34cfd'},
}
META={
71:('UFS 请求表 entry→slot 对应','2/4/8/16 槽，以 2s 映射至普通非重叠请求表位，乱序完成，混合 OCS','按原 slot 的 OCS/回调状态和唯一次数独立核对','UfsAsyncQueue.h'),
72:('恢复准备窗口中的普通新请求','恢复 prepareRequeue 锁外回调中提交新 slot，两个 entry 偏移，已有两槽','按先前/新增请求的 prepared、held、requeued、完成次数区分','UfsAsyncQueue.h'),
73:('恢复失败的请求归属与 live 状态','停止/未停止×超时/普通 fatal 软件原因，已有及期间新增的直接/回调请求','旧请求的原失败原因和仍 live 标志、新请求的不同归属与不可继续提交','UfsAsyncQueue.h'),
74:('设备耗时与延迟回调的统计边界','直接等待+延迟回调，同 IRQ，两组延时各取零/1/大于1','设备时间算两命令提交到 IRQ 之和，callback latency 仅计延迟回调并不重复入账','UfsAsyncQueue.h'),
75:('CPU QoS hold 失败后恢复','相继 1–8 次正常拒绝 hold，下一次可用，2tick/us，普通请求退场','拒绝不产生成功租约、下一次获取；单次最后退场 arm 和释放正确记账','UfsCpuQos.h'),
76:('CPU QoS quiesce 与恢复时在途计数','1–8 个普通命令跨软件 quiesce/resume；陈旧定时器及重复状态调用','quiesce 一次释放、不继续 hold；resume 恢复一个租约；定时器不重复释放','UfsCpuQos.h'),
77:('Memoryless 缓冲池逆时间入列后的最早到期','两次给还分别采样 2000/1000ms，但先新后旧入锁；4 组 trim 时间','独立绝对 expiry=16000ms；对旧真实 FC8 头逐字节重放，非构造 mutant','MemorylessPool.h'),
78:('pipeline variant 内存不足与编译拒绝语义','每组 1–8 次 nullopt 暂时失败、已完成指针、engaged nullptr 拒绝','空 optional 可重试；编译拒绝必须缓存；不同 key 不互相污染','PipelineVariants.h'),
79:('pipeline variant 同 key 并发选出唯一结果','12 次真实 4 主机线程 barrier 同时进入 maker；各返回不同普通指针','同一 key 的所有并发调用取得同一决胜结果，后续缓存命中；不锁住 maker','PipelineVariants.h'),
80:('retirement 资源 newest 不包含已完成或拒绝工作','16 种八个任务的普通零值拒绝模式；逐值完成、三种资源','独立串行表及继承前序 value 的拒绝任务，核对已完成顺序和三资源最大待完成值','Retirement.h'),
81:('shader 稀疏 buffer/stride 记录','固定 seed 1024 组 buffer+stride 稀疏位图（31 slot）','逐位枚举分别累加 8/4 字节，核对真实 offset/记录末端','shader_abi.h'),
82:('shader texture 两个 64-bit bank 的连续记录','固定 seed 512 组双 64-bit texture mask，逐一遍历 128 slot','逐位置遍历独立累加，验证 63/64 边界与高半 bank 前缀','shader_abi.h'),
83:('shader sampler/共享内存/coded 区段不重叠','400组含恒定 sampler 高位、稀疏 threadgroup、动态 stride 和 coded texture','独立逐项字节账本：4-byte sampler/共享内存/stride 与完整 TextureCodes','shader_abi.h'),
84:('shader 间接命令表和直接记录语义','800 组正常 buffer、stride、grid 和共享内存位图','ofCommands 后独立验证 16-byte buffer 表、stride、grid 所有权及保留资源','shader_abi.h'),
85:('shader 尾部 Grid/PassArguments/Tessellation 对齐','20×12 个前缀长度×5种尾部记录（无、grid、positions、tiles、tessellation）','按 4/8 byte ABI 边界计算预期大小和 offset；核对类型字节数','shader_abi.h'),
86:('两视图 layer/viewport ID 编码','全部 2048 layer×16 viewport，双视图互补字段','按两个 16-bit 半字独立解析层、viewport 和 valid bit','shader_abi.h'),
87:('shader 函数句柄字节语义','16 个普通名称，ASCII/UTF-8/空名；Python 独立生成 golden','Python 无符号模 2^64 的 FNV-1a 后混合与低值保留字段对照，不声称无碰撞','shader_abi.h'),
88:('纹理 descriptor ID 与 writable level 间距','六基槽×六间距×1–12 mip；全部合法小索引','解码 ID 两半，以累积固定间距列出逐级普通写 descriptor 槽','shader_abi.h'),
89:('draw command 记录布局的继承组合','4×4 合法 buffer 数×16 pipeline/buffer/stride/patch 组合','独立几何字节账本：header/表/绑定/stride/draw/tail 的字段和长度','shader_abi.h'),
90:('dispatch command 记录布局及动态表对齐','0–31 threadgroup buffers×4个普通 buffer 数×继承或不继承','按结构大小、共享内存字和末尾字段计算 16 字节对齐，检查独立表位置','shader_abi.h'),
}
def dig(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def handle(s):
    n=0xcbf29ce484222325
    for i in s.encode('utf-8'): n=((n^i)*0x100000001b3)%(2**64)
    n=n^n//2**32
    return n if n%2**32>2 else n+3
def run(stage:Path,work:Path,fc8:Path|None=None):
    stage=Path(stage).resolve();work=Path(work).resolve()
    ufs=stage/UFS.rstrip('/');fc=(Path(fc8).resolve() if fc8 else stage/FC.rstrip('/'))
    ufs_files={str(p):ufs/Path(p).name for p in HEADERS if p.startswith(UFS)}
    fc_files={str(p):fc/p.removeprefix(FC) for p in HEADERS if p.startswith(FC)}
    files=ufs_files|fc_files
    pins={name:dig(path) for name,path in files.items()}
    for name,wanted in HEADERS.items():
        if pins[name] not in wanted: raise ValueError('unexpected actual storage/ABI header: '+name)
    work.mkdir(parents=True,exist_ok=True)
    host=os.environ.get('Y700_HOST_CXX',os.environ.get('CXX','c++'))
    flags=['-std=c++20','-Wall','-Wextra','-Werror','-O1','-g','-pthread','-fsanitize=address,undefined','-fno-sanitize-recover=all']
    if sys.platform.startswith('linux'):flags+=['-fno-pie','-no-pie']
    # Full shader_abi.h is used unchanged: no used declaration in this CPU header
    # needs Vulkan. Empty boundary header intentionally provides no API/type.
    (work/'vulkan').mkdir(exist_ok=True);(work/'vulkan/vulkan_core.h').write_text('// No Vulkan declarations supplied: portable header audit only.\n')
    names=["","a","A","main","kernel","vertex","fragment","map","vector_add","outer.inner","métal","着色器","a0","a1","foo_bar","foo.bar"]
    (work/'handles.inc').write_text('const std::array<uint64_t,16> handles{'+','.join(str(handle(x))+'ull' for x in names)+'};\n')
    env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0:halt_on_error=1',UBSAN_OPTIONS='halt_on_error=1')
    f=work/'native';abi=work/'abi'
    sp.run([host,*flags,'-I',ufs,'-I',fc/'driver',HERE/'storage.cpp','-o',f],env=env,check=True)
    abi_flags=[*flags,'-Wno-missing-field-initializers']
    sp.run([host,*abi_flags,'-I',work,'-I',fc,HERE/'storage_abi.cpp','-o',abi],env=env,check=True)
    versions=sp.check_output([host,'--version'],text=True).splitlines()[0]
    def replay(exe,round_):
        proc=sp.run([exe,str(round_)],env=env,capture_output=True,text=True,timeout=90)
        row=json.loads(proc.stdout)
        if (proc.returncode!=(2 if row['mismatches'] else 0) or
            row['checks']<=0 or any(not l.startswith('behavior mismatch ') for l in proc.stderr.splitlines())):
            raise ValueError(f'R{round_} abnormal execution: {proc.returncode}, {proc.stderr}')
        return row|{'exit':proc.returncode,'stderr':proc.stderr.splitlines()}
    memory=FC+'driver/MemorylessPool.h'
    oldwork=work/'before';(oldwork/'driver').mkdir(parents=True,exist_ok=True)
    historical=oldwork/'driver/MemorylessPool.h';historical.write_bytes(files[memory].read_bytes())
    if pins[memory]==FIXED:
        sp.run(['git','apply','--no-index','--reverse','--whitespace=error',HERE/'storage_memoryless.patch'],cwd=oldwork,check=True)
    if dig(historical)!=OLD:raise ValueError('historical cache pool bytes differ from real old FC8')
    before=work/'native-historical'
    sp.run([host,*flags,'-I',oldwork/'driver','-I',ufs,'-I',fc/'driver',HERE/'storage.cpp','-o',before],env=env,check=True)
    old_result=replay(before,77)
    if old_result['checks']!=16 or old_result['mismatches']!=4:raise ValueError('historical R77 differential absent')
    result={}
    for n,(title,inputs,oracle,name) in META.items():
        binary=(abi if n>=81 else f)
        observation=replay(binary,n)
        path=next(p for p in HEADERS if p.endswith('/'+name))
        row={'round':n,'title_zh':title,'purpose':title,'input':inputs,'source_file':path,'source_sha256':pins[path],
             'source':{path:pins[path]},'checks':observation['checks'],'mismatches':observation['mismatches'],
             'status':'PASS' if observation['mismatches']==0 else 'FAIL',
             'comparison_type':'independent mathematical / state ledger oracle',
             'comparison_result':oracle,'candidate':observation,
             'compile_flags':abi_flags if n>=81 else flags,'compiler':versions,
             'test_file':'storage_abi.cpp' if n>=81 else 'storage.cpp',
             'limits':('真实生产头文件 CPU-only 记录字段；空 Vulkan include 并未替代任何使用的声明，无 shader/Metal/硬件执行。'
                       if n>=81 else '真实生成 C++ 头文件；唯一端口/时钟/资源/队列边界为主机 fixture；不触及设备、内核调度或 GPU。'),
             'runtime_flags':{'ASAN_OPTIONS':env['ASAN_OPTIONS'],'UBSAN_OPTIONS':env['UBSAN_OPTIONS'],'timeout_seconds':90}}
        if n==77:
            row['comparison_type']='真实旧 1.1 FC8 生成字节，与已修正实际候选的差分'
            row['comparison_result']={'oracle':oracle,'historical_sha256':OLD,'historical':old_result,
                'candidate_sha256':pins[path],'fixed_stage':pins[path]==FIXED}
        result[str(n)]=row
        print(f"R{n}: {row['status']} checks={row['checks']} mismatches={row['mismatches']}",flush=True)
    return result
def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--stage',type=Path,required=True);p.add_argument('--out',type=Path,required=True)
    p.add_argument('--fc8',type=Path,help='optional separately generated exact FC8 directory for development only')
    a=p.parse_args();stage=a.stage.resolve();out=a.out.resolve()
    if out.exists() or a.out.is_symlink() or out.is_relative_to(stage) or out.is_relative_to(HERE.parents[2]):p.error('new external output is required')
    out.mkdir();data=run(stage,out/'work',a.fc8)
    (out/'verification.json').write_text(json.dumps(data,ensure_ascii=False,indent=2,sort_keys=True)+'\n')
    return int(any(v['status']!='PASS' for v in data.values()))*2
if __name__=='__main__':sys.exit(main())
