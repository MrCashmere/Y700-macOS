# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Fetch immutable build dependencies only. No firmware or device access."""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import shutil
import os
from pathlib import Path
import subprocess as sp
import tempfile
import tomllib

SRC = Path(__file__).resolve().parents[1]
ROOT = SRC.parent
CACHE = ROOT / "cache"
URL = "https://github.com/yzddmr6/onepluspad-2pro-macos"
REVS = {
    "0.14.0": ("upstream-014", "190aa67ffd3069f0e4b33e0123f2e9b8c246e615"),
    "0.15.0": ("turnip-upstream-015", "c5dee36fa8637bc6b558168fc0609f5ae8750547"),
}
CONDA = {
    "clang-18-18.1.8-default_hf90f093_9.conda": "3b3e0ab23f4b473e89f756c65208f5a3cfb0ddc52114dbc6cc25a25eb238618a",
    "libclang-cpp18.1-18.1.8-default_hf90f093_9.conda": "23eb5b180fadbe0b9a1d1aa123e44ef7ff774174b8a43fa40495c4ecc80f1328",
    "libllvm18-18.1.8-hc4b4ae8_3.conda": "eaf337e7323555705ef8fad64778de506828d3b6deab2493170c6fe8ad4b7a76",
    "llvm-tools-18-18.1.8-default_h3f49643_9.conda": "255855000de11567254be23dfddc270282aa439ccb983a73c565ede8ddb0f3b3",
}
WHEEL = "https://files.pythonhosted.org/packages/6c/ae/4943c6f8524d729ec7d5e69df6407ea05d710fe77471d91cecf3fc64eb57/unicorn-2.1.4-cp37-abi3-macosx_11_0_arm64.whl"
PINS = SRC / "y700-macos/pins"
APPLE = tomllib.loads((PINS / "apple.lock.toml").read_text())
KERNEL, = [m for m in APPLE["member"] if m["file"] == "kernelcache.release.mac17j"]


def sha(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def check(ok, reason):
    if not ok:
        raise ValueError(reason)


# Origin: yzddmr6/onepluspad-2pro-macos a0e8420 and 65739f1, release downloads.
# Preserve the host builder's HTTPS-only curl policy, deadlines and clean scratch directory.
CURL = ["curl", "-q", "--proto", "=https", "-fLsS", "--retry", "3", "--retry-all-errors",
        "--connect-timeout", "20", "--max-time", "600"]
PIECE = 4 << 20
CONNECTIONS = 8


def release_file(url, part, size):
    """Only a pinned length can schedule work. A server may ignore the initial Range."""
    def read(start):
        end = min(size, start + PIECE)
        block = part.with_name(f"block-{start}")
        header = block.with_suffix(".headers")
        limit = size if start == 0 else end - start
        sp.run([*CURL, "--range", f"{start}-{end-1}", "--max-filesize", str(limit),
                "--dump-header", header, "-o", block, url], check=True)
        # Curl includes proxy and redirection headers. Only the last response
        # describes this body. A partial reply must identify the exact interval.
        data = header.read_bytes().replace(b"\r\n", b"\n")
        check(data.endswith(b"\n\n"), "incomplete release headers")
        lines = data.rstrip(b"\n").split(b"\n\n")[-1].splitlines()
        status = lines[0].split() if lines else []
        check(len(status) >= 2 and status[0].startswith(b"HTTP/"), "missing release status")
        ranges = [line.split(b":", 1)[1].strip().lower() for line in lines[1:]
                  if line.lower().startswith(b"content-range:")]
        if start == 0 and status[1] == b"200":
            check(not ranges and block.stat().st_size == size, "wrong release length")
        else:
            expected = f"bytes {start}-{end-1}/{size}".encode()
            check(status[1] == b"206" and ranges == [expected] and block.stat().st_size == end - start,
                  f"wrong release range at {start}")
        return block

    first = read(0)
    first.rename(part)
    if part.stat().st_size == size:
        return
    with part.open("ab") as out, ThreadPoolExecutor(max_workers=CONNECTIONS) as pool:
        for block in pool.map(read, range(PIECE, size, PIECE)):
            with block.open("rb") as stream:
                shutil.copyfileobj(stream, out)
            block.unlink()


def get(path, url, digest, offline, *flags, size=None):
    path.parent.mkdir(parents=True, exist_ok=True)
    check(not path.is_symlink(), path)
    if not path.exists() and not offline:
        with tempfile.TemporaryDirectory(dir=path.parent) as tmp:
            part = Path(tmp) / "download"
            if size is not None and size > PIECE and not flags:
                release_file(url, part, size)
            else:
                sp.run([*CURL, *flags, "-o", part, url], check=True)
            check(part.is_file() and (size is None or part.stat().st_size == size) and sha(part) == digest,
                  "download digest mismatch: " + path.name)
            # A concurrent fetch can win publication. Never replace its file.
            try:
                os.link(part, path)
            except FileExistsError:
                pass
    check(not path.is_symlink() and path.is_file() and (size is None or path.stat().st_size == size)
          and sha(path) == digest, f"missing or invalid {path}")
    print("PASS", path.relative_to(ROOT))


def archive_tool(offline):
    get(CACHE/"7z.tar.xz", "https://www.7-zip.org/a/7z2501-mac.tar.xz",
        "26aa75bc262bb10bf0805617b95569c3035c2c590a99f7db55c7e9607b2685e0", offline)


def fetch(offline=False):
    for ver, (folder, rev) in REVS.items():
        repo = ROOT / folder
        if not repo.exists() and not offline:
            sp.run(["git", "clone", "--depth", "1", "-b", "v"+ver, URL+".git", repo], check=True)
        def git(*args):
            return sp.check_output(["git", "-C", repo, *args], text=True).strip()
        check(git("rev-parse", "HEAD") == rev and not git("status", "--porcelain"), folder)
        print("PASS", ver, rev)
    for name, digest in CONDA.items():
        get(CACHE/name, "https://conda.anaconda.org/conda-forge/osx-arm64/"+name, digest, offline)
    archive_tool(offline)
    get(CACHE/"unicorn.whl", WHEEL, "d6c93e0f60328d8f4a1792af3f834137a28050fcc2305f2ec01efe8558a9844e", offline)
    get(CACHE/"v014.tar.zst", URL+"/releases/download/v0.14.0/erhai-prebuilt-kernel.tar.zst",
        "fa38cfa66ee15dd9d5805d2c71da6a6a171d3fba655e21dd81986c5676943a07", offline)
    # Sizes from the pinned release and its independently verified archive records.
    for name, (size, digest) in {
        "prebuilt-manifest.json": (3932, "736fc66795c260da2d1326521eb51e64f2adb5efe2a8530b0be5147862df3a52"),
        "erhai-prebuilt-kernel.tar.zst": (9129940, "394b57866975861e43fa8857f1cc5cb7e167cb9c5df83a6045e457634c0410e5"),
        "erhai-prebuilt-userland.tar.zst": (4037922, "4a2b8e592b0c227a7bf48e66085403780bc18ba499a8afbd56e7e35d4e2e61c9"),
    }.items():
        get(ROOT/"turnip-inputs"/name, URL+"/releases/download/v0.15.0/"+name, digest, offline, size=size)
    start = KERNEL["header"]
    length = KERNEL["compressed"] + 1000
    get(CACHE/"kernel.zip.part", APPLE["source"][KERNEL["source"]]["url"],
        "64b1d007eb34e24192057db9e63e7d6fa70a8607550591d3f8d3c209f4d447bf", offline,
        "--range", f"{start}-{start+length-1}", "--max-filesize", str(length))


if __name__ == "__main__":
    os.umask(0o077)
    fetch()
