# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Opt-in v1.1 source backport to the fully staged FC DP tree, not an installer."""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
SUB = Path("drivers/soc/dp")
SHA = {
    "DpLinkTrain.h": ("9f0f511659148ebbee9800f2d8fe6142fcb00d6d531d5284e47d3eece7b23382",
        "5c66063acd6f446e3310c602f54aa59a2c75f73fa2d13d3a4b8f03bfeab1d531"),
    "tests/dp_d0_host.cpp": ("3a014a8c3ba91e73fdcc941ad1b3938e7ad237fa5244b7873a56fa3ba74d21eb",
        "dc1b7d3404edf90995a37489a03a9bccb7a31cb437117b6b15e8e3604e13c655"),
    "tests/dp_edid_aux_stress_host.cpp": ("686fb796f9e18cd253e6582cbf358d8c92b04e6e67735bba13c31d3ddbeb5878",
        "a82f0af6575ae981b3a55b3694c25556f634d5aba436289e34429f183177db48"),
    "tests/DpHandoffModel.h": ("8d28c3e4635c91cece23f90f1281c5dc6c2c24442e84290aa938908577ced420",
        "5599627904685120cbb1d43685203c1b525e713534ba0203b30f9ff4aa6cc5f7"),
    "tests/dp_d6_handoff_host.cpp": ("c970222ba9ca475db2e1941ce93632805bba040ebe69955b636f93a29c17e84d",
        "ab250dccf391fffb709e5a33598dafc24bf0527f974e48180066fa337dad3dd2"),
}

def match(dp, version):
    for name, pair in SHA.items():
        path = dp / SUB / name
        if path.resolve() != dp / SUB / name or hashlib.sha256(path.read_bytes()).hexdigest() != pair[version]:
            raise ValueError("unexpected FC DP source or symlink: " + name)

def stage(dp):
    """Stage after the complete TM100 FC display (including IRQ relock and mode restore)."""
    dp = Path(dp).resolve(strict=True)
    match(dp, 0)
    # Apply without any dependency on the enclosing checkout. Validate all results
    # before changing even the first file, and do not follow links in the FC tree.
    with tempfile.TemporaryDirectory(prefix="tm110-dp-") as tmp:
        tree = Path(tmp).resolve()
        for name in SHA:
            dest = tree / SUB / name
            dest.parent.mkdir(exist_ok=True, parents=True)
            shutil.copyfile(dp / SUB / name, dest)
        subprocess.run(["git", "apply", "--no-index", "--whitespace=error", HERE / "fc-dp-aux.patch"],
                       cwd=tree, check=True, env={**os.environ,"GIT_CEILING_DIRECTORIES":str(tree.parent)})
        match(tree, 1)
        for name in SHA:
            dst = dp / SUB / name
            # Replace rather than mutating a possibly hard-linked template in place.
            with tempfile.NamedTemporaryFile(dir=dst.parent,delete=False) as f:
                temp = Path(f.name)
                try:
                    f.write((tree / SUB / name).read_bytes())
                    f.flush()
                    shutil.copymode(dst, temp)
                    os.replace(temp, dst)
                finally:
                    temp.unlink(missing_ok=True)
    match(dp, 1)
