# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Linux controlled Mesa comparison: same 1.1 frontend, GPU shim and FC9001, vary only patches 0060..0067."""
import concurrent.futures
import json
import os
from pathlib import Path
import re
import runpy
import shlex
import shutil
import subprocess as sp
import sys
import run

HERE=Path(__file__).resolve().parent
def refs(root,lab,dst,llvm):
    work=dst/"older";work.mkdir()
    delta=[p for p in (root/"mesa/series").read_text().splitlines() if re.match(r"^006[0-7]-",p)]
    paths=sorted({name for f in delta for name in re.findall(r"^--- a/([^\t\n]+)",(root/"mesa"/f).read_text(),re.M)})
    if len(delta)!=8 or len(paths)!=6:raise ValueError("unexpected Mesa compiler change set")
    for p in paths:
        out=work/p;out.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(lab/"mesa"/p,out)
    for f in reversed(delta):
        sp.run(["git","apply","--reverse","--no-index",root/"mesa"/f],cwd=work,env={**run.offline(),"GIT_CEILING_DIRECTORIES":str(work.parent)},check=True)
    build=lab/"build"
    commands=json.loads((build/"compile_commands.json").read_text());replacements={}
    def unit(p):
        actual=lab/"mesa"/p
        rows=[r for r in commands if (Path(r["directory"])/r["file"]).resolve()==actual]
        if len(rows)!=1:raise ValueError("ambiguous compile command "+p)
        row=rows[0];out=work/(Path(p).name+".o");tokens=iter(shlex.split(row["command"]));args=[]
        for tok in tokens:
            if tok in ("-MF","-MQ","-MT","-o"):next(tokens)
            elif tok not in ("-MD","-MMD",row["file"]):args.append(tok)
        sp.run([*args,work/p,"-o",out],cwd=row["directory"],check=True)
        return (Path(row["directory"])/row["output"]).resolve(),out
    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:replacements=dict(pool.map(unit,paths))
    archives={}
    for rel in ("src/compiler/nir/libnir.a","src/freedreno/ir3/libfreedreno_ir3.a"):
        members=[Path(x).resolve() if Path(x).is_absolute() else (build/x).resolve() for x in
                 sp.check_output(["ar","t",rel],cwd=build,text=True).splitlines()]
        # No duplicated object names: the archive stores object file paths (thin GNU archive).
        swapped=sum(x in replacements for x in members)
        if swapped!=3:raise ValueError("three Mesa replacement units required per archive")
        alt=work/Path(rel).name
        sp.run(["ar","rcsT",alt,*(replacements.get(x,x) for x in members)],cwd=build,check=True)
        archives[rel]=alt
    module=runpy.run_path(str(root/"tests/compiler/build.py"))
    line=sp.check_output(["ninja","-C",build,"-t","commands",module["TURNIP"]],text=True).splitlines()[-1]
    flags=module["without"](shlex.split(line),("-Wl,-soname","-Wl,--version-script","-Wl,--no-undefined"),("-o","-Wl,--version-script"))
    if any(flags.count(n)!=1 for n in archives):raise ValueError("missing Mesa archive in original linker command")
    libs=runpy.run_path(str(root/"tools/metal_compiler.py"))["LLVM_LIBRARIES"]
    objects=sorted((lab/"compiler").glob("*.o"))
    if {p.stem for p in objects}!={p.stem for p in (root/"compiler").glob("*.cpp")}|{"translate"}:
        raise ValueError("incomplete 1.1 frontend object cohort")
    sp.run(["c++","-shared","-o",work/"compiler.so",*objects,*(archives.get(x,x) for x in flags),"-Wl,--start-group",
            *(llvm/f"lib/libLLVM{n}.a" for n in libs),"-Wl,--end-group","-lpthread","-ldl","-lz","-Wl,--no-undefined","-Wl,--exclude-libs,ALL"],cwd=build,check=True)
    (work/"gpu.so").symlink_to((lab/"gpu.so").resolve())
    return work

def one(root,kind):
    # Each OS process measures one shader compile. Reuse public AIR test IR generators.
    sys.path.insert(0,str(root/"tests/compiler"))
    import lab,test_memory,hashlib,struct,time
    if kind=="fences":
        n,depth=160,48
        enter="".join(f"%c{i} = icmp ugt i32 %w, {i}\nbr i1 %c{i}, label %in{i}, label %after{i}\nin{i}:\ncall void @air.atomic.fence(i32 1, i32 4, i32 2)\n" for i in range(depth))
        leave="".join(f"br label %after{i}\nafter{i}:\n" for i in reversed(range(depth)))
        src=test_memory.Branches().array(n,enter+leave);decl="declare void @air.atomic.fence(i32, i32, i32)";params=[0,7,33];expect=[1,22,100]
    elif kind=="address":
        src=test_memory.Addresses().shader(3,5,6,2);decl="";params=[0,1,7];expect=[]
        for v in params:
            a=[v<<2]*5
            for _ in range(3*v):a=[*a[1:],a[0]<<2]
            x=a[0]
            for i in range(6):x=(4*x)^(a[0]+4*i+3 & -4)
            expect.append(((x+2**31)%2**32)-2**31)
    else:raise ValueError("unknown case")
    Path("/proc/self/clear_refs").write_text("5")
    before=test_memory.peak();start=time.process_time_ns()
    nir,header=test_memory.compile(src,decl);nanos=time.process_time_ns()-start;delta=test_memory.peak()-before
    values=[]
    for v in params:
        mem=lab.Buffer(struct.pack("<i",v))
        lab.dispatch(nir,header,lab.record(header,lab.Heap(),{0:mem.address}),(1,1,1),(1,1,1))
        values.append(struct.unpack("<i",mem.bytes())[0])
    if values!=expect:raise ValueError(f"{kind} results {values} expected {expect}")
    print(json.dumps(dict(output=values,nir_sha256=hashlib.sha256(nir).hexdigest(),cpu_ns=nanos,peak_delta_bytes=delta)))

def exercise(root,llvm,lab,out,env):
    dst=out/"mesa-comparison";dst.mkdir()
    old=refs(root,lab,dst,llvm)
    imports=dict(old=old,new=lab)
    res={}
    for kind in ("fences","address"):
        rows={"old":[],"new":[]}
        for v in ("old","new","new","old","old","new"):
            row=json.loads(sp.check_output([sys.executable,"-B",__file__,"one",root,kind],env={**env,"METAL_COMPILER_LAB":str(imports[v])},timeout=75,text=True))
            rows[v].append(row)
        if len({tuple(r["output"]) for sub in rows.values() for r in sub})!=1:raise ValueError("Mesa changed shader output")
        res[kind]=rows
    return dict(status="PASS",vary="Only 0060..0067; both compiled with 1.1 frontend and FC9001; same lavapipe",samples=res)

if __name__=="__main__":
    if sys.argv[1:2]!=["one"] or len(sys.argv)!=4:raise SystemExit("Use lavapipe.py --mesa-pair")
    one(Path(sys.argv[2]),sys.argv[3])
