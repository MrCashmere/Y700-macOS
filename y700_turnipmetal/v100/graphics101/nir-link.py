# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Link the probe to the isolated, real Mesa NIR static libs (not a headers stub)."""
from pathlib import Path
import json,shlex,subprocess as s,sys
src=Path(__file__).resolve().with_name('nir-probe.c')
build,out=map(lambda x:Path(x).resolve(),sys.argv[1:])
cmds=json.loads((build/'compile_commands.json').read_text())
rows=[x for x in cmds if x['file'].endswith('/nir_opt_copy_prop_vars.c')]
if len(rows)!=1:raise RuntimeError('need the actual optimization pass')
raw=iter(shlex.split(rows[0]['command']));flags=[]
for word in raw:
    if word in ('-MF','-MQ','-o'):next(raw)
    elif word not in ('-MD','-c') and not word.endswith('/nir_opt_copy_prop_vars.c'):
        flags.append(word)
s.run([*flags,'-c',src,'-o',out.with_suffix('.o')],cwd=build,check=True)
libs=['src/compiler/nir/libnir.a','src/compiler/libcompiler.a','src/util/libmesa_util.a','src/util/blake3/libblake3.a','src/c11/impl/libmesa_util_c11.a']
s.run(['c++',out.with_suffix('.o'),'-Wl,--start-group',*libs,'-Wl,--end-group','-lm','-lpthread','-ldl','-lz','-o',out],cwd=build,check=True)
