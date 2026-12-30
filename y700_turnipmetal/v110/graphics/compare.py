# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Paired AIR front ends; same Mesa, software execution, LLVM, shader tests and C ABI."""
import runpy
import subprocess as sp
import sys
import run
# Four observable changes and one previously supported negative control, no timing assertions.
CASES=("test_builtins.Builtins.test_round_signed_zero", "test_builtins.Builtins.test_bfloat_arithmetic",
       "test_memory.Clears.test_of_as_much_as_a_buffer_says",
       "test_stages.CodedTextures.test_sample_ending_at_the_bias",
       "test_stages.CodedTextures.test_sample_still_requires_the_bias")
EXPECTED_OLD = {CASES[0]: "want -0.0 (0x80000000)", CASES[1]: "AssertionError: Lists differ:",
                CASES[2]: "llvm.memset.p1.i64 needs a constant operand",
                CASES[3]: "air.sample_texture_2d.v4f32 has too few operands"}
def exercise(old,root,llvm,lab,out,env):
    run.head(old,run.OLD)
    oldsrc=out/"previous-frontend-source"; oldsrc.mkdir()
    run.export(old,run.OLD,["compiler","tests/compiler/translate.cpp","shader_abi.h","nir_commands.h",
                             "LICENSE","NOTICE","LICENSES"],oldsrc)
    for name in ("shader_abi.h","nir_commands.h"):
        if (root/name).read_bytes()!=(oldsrc/name).read_bytes():
            raise ValueError("cannot pair different shader/command ABIs")
    before=out/"previous-frontend-lab";before.mkdir()
    # Same backend and test Vulkan implementation, only compiler/ and translation adapter change.
    (before/"gpu.so").symlink_to((lab/"gpu.so").resolve())
    module=runpy.run_path(str(root/"tests/compiler/build.py"))
    names=runpy.run_path(str(root/"tools/metal_compiler.py"))["LLVM_LIBRARIES"]
    module["Lab"](lab/"mesa",lab/"build").library(before/"compiler.so",
        [*sorted((oldsrc/"compiler").glob("*.cpp")),oldsrc/"tests/compiler/translate.cpp"],"tu_shader.cc",module["TURNIP"],
        [llvm/"include"], [llvm/f"lib/libLLVM{n}.a" for n in names])
    results={}
    for name in CASES:
        row={}
        for label,ds in (("old",before),("new",lab)):
            path=out/f"{label}.{name}.log"
            child={**env,"METAL_COMPILER_LAB":str(ds)}
            with path.open("w") as f:
                r=sp.run([sys.executable,"-B","-m","unittest","-v",name],cwd=root/"tests/compiler",env=child,
                         stdout=f,stderr=sp.STDOUT)
            data=path.read_text()
            if r.returncode not in (0,1) or "Ran 1 test in " not in data or "Failed to import test module" in data:
                raise ValueError(f"unexpected infrastructure error: {path}")
            if r.returncode==0 and not data.rstrip().endswith("\nOK"):raise ValueError(f"unverified pass: {path}")
            if label=="old" and name in EXPECTED_OLD and EXPECTED_OLD[name] not in data:
                raise ValueError(f"missing expected old regression: {path}")
            row[label]={"exit":r.returncode,"sha256":run.sha(path)}
        results[name]=row
        if row["new"]["exit"] or row["old"]["exit"]!=int(name!=CASES[-1]):
            raise ValueError(f"unexpected paired result: {name}, {row}")
    return {"status":"PASS","scope":"two real AIR front ends, identical 1.1.0 Mesa/lavapipe+FC9001; not a comparison of two complete graphics stacks","cases":results}
