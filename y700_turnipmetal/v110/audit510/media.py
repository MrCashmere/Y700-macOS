# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""R391–430, portable normal audio, camera, and video implementation contracts.
All buffers synthetic. Stage generators are the same retained public-source
generators used by TM100/TM110. Audio dictionary collections and Mach header
are modeled. No device I/O or real Apple/DSP/ISP/VPU runtime."""
from pathlib import Path
import hashlib
import json
import os
import shlex
import subprocess as sp
import sys
from types import SimpleNamespace

HERE=Path(__file__).resolve().parent
BASE="y700-macos/drivers/soc/"
V100="y700_turnipmetal/v100/"
A=BASE+"audio/Sm8750Audio/"
V=BASE+"video/"
E=V100+"camera_candidate.py"
ISPS=[E,"y700-macos/userland/camera-extension/ErhaiCameraIsp.h","y700_camera/calibrated/stream.patch"]

# Chinese titles describe each independent ordinary functional contract.
SPEC={
391:("音频控制通知完整64字节用户ABI映射（Mach头为现有模型）",[A+"AudioControlNotification.h",BASE+"audio/tests/host/mach/message.h"]),
392:("麦克风与扬声器路由控件共存、命名及选择器顺序（集合模型）",[A+"AudioDataSource.h"]),
393:("音源控件八种逐点分配失败，无半成品、旧条目仍在（集合模型）",[A+"AudioDataSource.h"]),
394:("音源控件每种逐点插入失败不发布半成品（集合模型）",[A+"AudioDataSource.h"]),
395:("输入电平字典单声道和双声道坐标类型及范围层次（集合模型）",[A+"AudioLevelDictionary.h"]),
396:("输入和扬声器增益字典两种分配失败均回滚且不变更原属性（集合模型）",[A+"AudioLevelDictionary.h",BASE+"audio/OutputVolume.h",V100+"audio_candidate.py"]),
397:("5/10ms音频运行批次切换，HAL模数和延迟合同不变",[A+"AudioTiming.h"]),
398:("输入输出独立曲线幅度与transfer字段保持不同（集合模型）",[A+"AudioLevelDictionary.h",BASE+"audio/OutputVolume.h",V100+"audio_candidate.py"]),
399:("合法声道映射包括八声道，未用槽与无效计数输出不变",[A+"Sm8750AudioReach.c"]),
400:("播放PCM合成格式序列化实际采样率、量化位宽和声道布局；仅内存",[A+"Sm8750AudioReach.c"]),
401:("自适应色彩校正矩阵每一行严格保持中性灰功率",ISPS),
402:("高ISO噪声下六个交叉颜色校正系数的软化四分步及上限",ISPS),
403:("低噪三乘三Bayer双线性对三条独立仿射颜色平面精确重建",ISPS),
404:("五乘五MHC高质量去马赛克在不同色相及斜率保持中性仿射梯度",ISPS),
405:("白平衡乘法独立通道以及进入色调曲线前高光饱和",ISPS),
406:("未校准灰场首次AWB初始化不依赖四种Bayer排列",ISPS),
407:("AWB场景变化连续30帧按独立几何递推收敛",ISPS),
408:("暗场高模拟ISO数字增益上限2.15/3.00精确阈值",ISPS),
409:("亮场降曝光数字增益保持0.85下限",ISPS),
410:("BGRA部分条带渲染通道顺序、alpha及未请求区域隔离",ISPS),
411:("BT.709视频亮度黑白范围、灰阶色度及行padding隔离",ISPS),
412:("13个位置边缘保持Sigma降噪的独立加权坐标和1LSB容差",ISPS),
413:("编码负载使用固定配置帧率且队列大小保持峰值",[V+"VideoLoad.h"]),
414:("解码帧率滚动窗口过密钳480、稀疏钳30且峰值不丢失",[V+"VideoLoad.h"]),
415:("视频stage1和stage2的VSP主导周期预算三倍关系",[V+"VideoLoad.h"]),
416:("多会话负载非栈顺序移除仍保持引用、合计与空尾部",[V+"VideoLoad.h"]),
417:("视频会话最后两序列耗尽后不再复用已关闭ID",[V+"VideoLoad.h"]),
418:("无法确认清理的会话保留槽，不影响其他正常槽循环",[V+"VideoLoad.h"]),
419:("同步视频正常提交、ACK和原始调用响应的唯一所有权",[V+"VideoStreamState.h"]),
420:("同步视频应答精确7999/8000/8001ms时间边界和单次失败应答",[V+"VideoStreamState.h"]),
421:("同步视频完成发送失败不得伪造ACK或成功应答，错误仍能单次返回",[V+"VideoStreamState.h"]),
422:("延迟异步请求的失败与主动无效化计划及真实发送结果联合",[V+"VideoStreamState.h"]),
423:("Tile视频退出期每个非空记录必有一次回调，空槽无回调",[V+"VideoStreamState.h"]),
424:("早槽复用不会使新同步提交越过更旧未发布请求",[V+"VideoStreamState.h"]),
425:("连续普通帧输入槽选择公平且EBD归还对应token",[V+"VideoStreamState.h"]),
426:("非显示视频图像完成不占RAW输出槽，下一显示图像正常复用",[V+"VideoStreamState.h"]),
427:("视频缓冲布局16KiB对齐、4KiB活跃页面和隔离空隙（纯布局）",[V+"VideoBuffers.h"]),
428:("视频活跃像素遍历正确跳过Y/UV填充及平面间隙",[V+"VideoBuffers.h"]),
429:("四种视频解码编码矩形与显示矩形尺寸的独立边界",[V+"vt/Sm8750VideoCaps.h"]),
430:("四种codec的ID/FourCC双向身份和位深策略",[V+"vt/Sm8750VideoCaps.h"]),
}
# Exact tested assertion inventory is pinned to reject partial/missing execution.
COUNTS={391: 54, 392: 42, 393: 25, 394: 49, 395: 56, 396: 4, 397: 25, 398: 40, 399: 20, 400: 234, 401: 1539, 402: 3138, 403: 3456, 404: 7056, 405: 144, 406: 32, 407: 90, 408: 6, 409: 16, 410: 1248, 411: 1728, 412: 96, 413: 8004, 414: 4, 415: 18, 416: 31, 417: 5, 418: 244, 419: 15, 420: 54, 421: 12, 422: 24, 423: 20, 424: 6, 425: 529, 426: 15, 427: 83, 428: 115561, 429: 392, 430: 25}
def sha(p): return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def run(ctx):
    root=Path(ctx.root).resolve();out=Path(ctx.out).resolve()/"media"
    out.mkdir()
    if out.is_relative_to(root): raise ValueError("external output required")
    v100=root/V100
    sys.path[:0]=[str(v100),str(root)]
    import camera_candidate, video_candidate, audio_candidate
    log=out/"media-compile.log";commands=[]
    def command(cmd):
        cmd=list(map(str,cmd));commands.append(cmd)
        with log.open("ab") as fh:
            fh.write(("$ "+shlex.join(cmd)+"\n").encode());fh.flush()
            sp.run(cmd,check=True,stdout=fh,stderr=sp.STDOUT,timeout=180)
    cam=camera_candidate.stage(root,out/"fc_camera")
    video=video_candidate.stage(root,out/"fc_video")
    audio=audio_candidate.stage(root,out/"fc_audio")
    audio_root=audio.parents[2];video_root=video.parents[2]
    command([sys.executable,"-B",audio/"board-header.py",audio_root/"boards/erhai/board.toml",out/"ErhaiAudioBoard.h"])
    command([sys.executable,"-B",video/"video-pin.py",video_root/"boards/erhai/board.toml",video_root/"pins/vendor-firmware.lock.toml",out/"ErhaiVideoBoard.h"])
    cc=os.environ.get("Y700_HOST_CC",os.environ.get("CC","gcc"))
    cxx=os.environ.get("Y700_HOST_CXX",os.environ.get("CXX","g++"))
    san=["-O1","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all"]
    if sys.platform.startswith("linux"):san+=["-fno-pie","-no-pie"]
    sc=audio/"Sm8750Audio"
    for name in ["Sm8750AudioReach","Sm8750Gpr"]:
        command([cc,"-std=c17",*san,"-I",out,"-I",sc,"-MMD","-MF",out/(name+".d"),"-c",sc/(name+".c"),"-o",out/(name+".o")])
    includes=[out,audio,sc,audio/"tests/host",cam,cam.parents[2]/"userland/camera-extension",video,video/"vt",video_root/"drivers/common/include"]
    command([cxx,"-std=c++20",*san,"-pthread","-MMD","-MF",out/"media.d",*sum((["-I",p] for p in includes),[]),
             HERE/"media_probe.cpp",out/"Sm8750AudioReach.o",out/"Sm8750Gpr.o","-o",out/"media-probe"])
    dependencies={}
    for d in sorted(out.glob("*.d")):
        for p in map(lambda p:Path(p).resolve(),shlex.split(d.read_text().replace("\\\n"," ").split(":",1)[1])):
            dependencies[str(p.relative_to(out) if p.is_relative_to(out) else p.relative_to(root) if p.is_relative_to(root) else p)]=sha(p)
    receipt={"commands":commands,"compiler":sp.check_output([cxx,"--version"],text=True).splitlines()[0],
     "inputs_sha256":dependencies,"stage_scripts_sha256":{str((v100/n).relative_to(root)):sha(v100/n) for n in ("camera_candidate.py","video_candidate.py","audio_candidate.py")},
     "camera_isp_source_sha256":sha(cam.parents[2]/"userland/camera-extension/ErhaiCameraIsp.h"),
     "camera_stage_scripts_sha256":{n:sha(root/n) for n in ("y700_camera/stage.py","y700_camera/elden.patch","y700_camera/calibrated/stream.patch",V100+"camera-wake.patch")},
     "scope":"Linux ordinary portable actual generated source + synthetic inputs; collection and user Mach header models; Apple CF/IOKit, native hardware and target media execution NOT RUN; ASan/UBSan, LSan disabled"}
    env=os.environ|{"ASAN_OPTIONS":"detect_leaks=0:halt_on_error=1","UBSAN_OPTIONS":"halt_on_error=1"}
    receipt["rows"]=[]
    for id,(title,sources) in SPEC.items():
        p=sp.run([str(out/"media-probe"),str(id)],capture_output=True,text=True,env=env,timeout=60)
        raw=out/f"R{id}.log"
        raw.write_text("$ media-probe "+str(id)+"\n"+p.stdout+p.stderr+"exit="+str(p.returncode)+"\n")
        try: metrics=json.loads(p.stdout)
        except Exception as e:raise RuntimeError(f"R{id} no measured metrics: {p.stderr}") from e
        # Verify exact assertion inventory, ID, process status and disagreements.
        actual={"checks":metrics["checks"],"mismatches":metrics["mismatches"],"exit":p.returncode,"stderr_empty":not bool(p.stderr),"round":metrics["round"]}
        expected={"checks":COUNTS[id],"mismatches":0,"exit":0,"stderr_empty":True,"round":id}
        if metrics["checks"]<=0:raise ValueError("no checks executed")
        row=dict(id=id,title=title,sources=sources,actual=actual,expected=expected,raw_sha256=sha(raw))
        receipt["rows"].append(row)
        (out/"media-result.json").write_text(json.dumps(receipt,ensure_ascii=False,indent=2)+"\n")
        ctx.row(id,title,sources,actual,expected)
        if actual!=expected:raise AssertionError((id,actual,p.stderr))
    receipt["compile_sha256"]=sha(log)
    (out/"media-result.json").write_text(json.dumps(receipt,ensure_ascii=False,indent=2)+"\n")

if __name__=="__main__":
    import argparse
    p=argparse.ArgumentParser();p.add_argument("--root",type=Path,required=True);p.add_argument("--out",type=Path,required=True)
    args=p.parse_args();args.out.mkdir()
    def row(id,title,source,actual,expected):
        print("R",id,actual,flush=True)
        if actual!=expected:raise AssertionError((id,actual,expected))
    run(SimpleNamespace(root=args.root,out=args.out,row=row))
