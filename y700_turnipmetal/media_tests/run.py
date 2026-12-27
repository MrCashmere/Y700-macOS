#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Generate silent AVC/HEVC controls and replay supported AUs in the staged TM03 decoder."""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import struct
import subprocess as sp
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import lab
import tm03


def ffmpeg():
    binary = os.getenv("IMAGEIO_FFMPEG_EXE")
    if not binary:
        import imageio_ffmpeg
        binary = imageio_ffmpeg.get_ffmpeg_exe()
    print(sp.check_output([binary, "-version"], text=True).splitlines()[0],
          hashlib.sha256(Path(binary).read_bytes()).hexdigest(), flush=True)
    return [binary, "-nostdin", "-v", "error", "-xerror"]


def generate(ff, path, hevc, depth):
    # Fixed GOPs with 3 B frames. Keep the 4K case bounded on small CI hosts.
    size = "3840x2160" if hevc and depth == 10 else "854x480"
    pattern = f"testsrc2=size={size}:rate=8,format=yuv420p{'10le' if depth == 10 else ''}"
    gop = "keyint=8:min-keyint=8:scenecut=0"
    codec = (["-c:v", "libx265", "-tag:v", "hvc1", "-x265-params",
              gop+":open-gop=1:bframes=3:b-adapt=0:info=0:pools=none:frame-threads=1:log-level=error"]
             if hevc else ["-c:v", "libx264", "-x264-params", gop+":threads=1"])
    sp.run([*ff, "-f", "lavfi", "-i", pattern, "-an", "-frames:v", "24", *codec,
            "-preset", "ultrafast", path], check=True)
    print(path.name, size, "SHA256", hashlib.sha256(path.read_bytes()).hexdigest(), flush=True)


def frames(ff, path, second=None):
    seek = ["-ss", str(second)] if second is not None else []
    result = sp.check_output([*ff, "-threads", "2", *seek, "-i", path,
                              "-fps_mode", "passthrough", "-f", "framehash", "-"], text=True)
    return [line.split(",")[-1].strip() for line in result.splitlines() if line.startswith("0,")]


def payload(path, tag):
    data = path.read_bytes()
    assert data.count(tag) == 1
    pos = data.index(tag)
    length, = struct.unpack_from(">I", data, pos-4)
    assert 8 < length <= len(data)-pos+4
    return data[pos+4:pos-4+length]


def append_packets(ff, path, fixture):
    # Only our single-track, non-fragmented fixture. FFmpeg supplies packet sizes
    # and presentation order independently of the native parser under test.
    media = payload(path, b"mdat")
    packets = sp.check_output([*ff, "-i", path, "-c", "copy", "-f", "framecrc", "-"], text=True)
    timeline = []
    for line in packets.splitlines():
        if line.startswith("0,"):
            pts, duration, size = map(int, line.split(",")[2:5])
            assert duration > 0 and pts % duration == 0 and 0 < size <= len(media)
            timeline.append(pts//duration)
            fixture.extend(struct.pack("<II", timeline[-1], size))
            fixture.extend(media[:size])
            media = media[size:]
    assert not media and sorted(timeline) == list(range(24))


def pps_offset(config, hevc):
    # Locate the first PPS in the encoder's record. Keep every length intact.
    if hevc:
        at = 23
        for _ in range(config[22]):
            kind, count = struct.unpack_from(">BH", config, at)
            at += 3
            if (kind & 63) == 34:
                assert count and config[at+2] >> 1 == 34
                break
            for _ in range(count):
                at += 2 + struct.unpack_from(">H", config, at)[0]
        else:
            raise AssertionError("missing HEVC PPS")
    else:
        assert (config[5] & 31) == 1
        at = 8 + struct.unpack_from(">H", config, 6)[0] + 1
        assert config[at-1] and (config[at+2] & 31) == 8
    assert not (config[at+2] & 0x80)
    return at + 2


def tests(tmp):
    if (not __debug__ or lab.output("git", "-C", tm03.UP, "rev-parse", "HEAD") != lab.REV
            or lab.output("git", "-C", tm03.UP, "status", "--porcelain")):
        raise RuntimeError("enable assertions and use a clean, pinned Turnip checkout")
    video = tm03.stage(tmp/"stage")
    decoder = (video/"vt/Sm8750VideoVTHost.cpp").read_text()

    def extract(begin, end):
        assert decoder.count(begin) == 1
        start = decoder.index(begin)
        return decoder[start:decoder.index(end, start)]

    (tmp/"Admit.inc").write_text(extract("constexpr int kBadData =", "Session *find(Client *c,") +
                                 extract("int admit(Session *s,", "void inventory(Client *c,"))
    (tmp/"Null.inc").write_text(extract("        if((flags&2)||s->frame.noOutput){",
                                       "        }else if(s->frame.index<") + "        }\n")
    (tmp/"Fallback.inc").write_text(extract("          uint64_t dbufTok=s->currentToken;",
                                           "        }\n      }\n    }\n    if(s->zcReady"))
    (tmp/"Supply.inc").write_text(extract("    if(s->zcReady&&!s->current", "    // A dropped initial RASL"))
    (tmp/"ResetSurfaces.inc").write_text(extract("  s->zcReady=false;s->zcDbufPending=false;",
                                                "  for(auto &in:s->inputs)"))
    for source in (video/"tests/hevc_random_access_host.cpp", video/"tests/hevc_host.cpp", HERE/"replay.cpp"):
        sp.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror",
                "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                "-I", tmp/"stage", "-I", video, "-I", video/"vt", "-I", tmp,
                source, "-o", tmp/source.stem], check=True)
    sp.run([tmp/"hevc_random_access_host"], check=True)
    sp.run([tmp/"hevc_host"], check=True)
    ff = ffmpeg()
    fixture = bytearray()
    outputs = []
    for name, hevc, depth in (("avc", False, 8), ("high10", False, 10),
                              ("hevc", True, 8), ("main10", True, 10)):
        path = tmp/(name+".mp4")
        generate(ff, path, hevc, depth)
        config = payload(path, b"hvcC" if hevc else b"avcC")
        fixture.extend(struct.pack("<I", len(config)) + config)
        reference = frames(ff, path)
        assert len(reference) == len(set(reference)) == 24
        for second in (1, 2, 1):
            assert frames(ff, path, second) == reference[second*8:], (name, second)
        if name == "high10":
            continue  # Valid software control, unsupported native configuration.
        fixture.extend(struct.pack("<I", pps_offset(config, hevc)))
        append_packets(ff, path, fixture)
        suffix = "hevc" if hevc else "h264"
        starts = (0, 8, 16, 8, 8) if hevc else (0, 8, 16, 8)
        for i, start in enumerate(starts):
            outputs.append((tmp/f"normalized-{name}-{i}.{suffix}", reference[start:]))
    sp.run([tmp/"replay", *(path for path, _ in outputs)], input=fixture, check=True)
    for stream, expected in outputs:
        assert frames(ff, stream) == expected, stream.name
    print("PASS TM03 normalized AVC8, HEVC8 and Main10 streams match all visible reference frames")
    print("PASS host software decode: AVC8, AVC High10, HEVC8, HEVC Main10 continuous and repeated seek")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--samples", type=Path, help="copy verified silent clips into a new external directory")
    args = parser.parse_args()
    if args.samples and tm03.ROOT in args.samples.resolve().parents:
        parser.error("keep generated media outside the repository")
    with tempfile.TemporaryDirectory() as folder:
        tests(Path(folder))
        if args.samples:
            args.samples.mkdir()
            for clip in Path(folder).glob("*.mp4"):
                shutil.copyfile(clip, args.samples/clip.name)
