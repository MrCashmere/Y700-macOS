# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Synthetic cache-record parser refusal only. Never claims a real Apple ABI test."""
from pathlib import Path
from tempfile import TemporaryDirectory
import hashlib,json,struct,sys
import driver_contract_gate as g
import bundle

def check(system):
    target=g.target_identity(system)
    assert target['build']=='26C91'
    with TemporaryDirectory(prefix='tm100-contract-fixture-') as tmp:
        d=Path(tmp);cache=d/'cache';cache.mkdir()
        main=cache/g.MAIN;sub=cache/(g.MAIN+'.1')
        def base(suffix=b'.1',count=1,offset=0x200):
            b=bytearray(1024);b[:16]=b'dyld_v1  arm64e\x00';struct.pack_into('<II',b,0x188,offset,count);b[0x218:0x218+len(suffix)]=suffix;main.write_bytes(b)
        base();sub.write_bytes(b'only a synthetic subcache record')
        def write(overrides=None,entries=None):
            r={**target,'files':entries if entries is not None else {p.name:bundle.digest(p) for p in (main,sub)}}
            r.update(overrides or {})
            record=d/'cache.json';record.write_text(json.dumps(r))
            return record,bundle.digest(record)
        def reject(record,sha):
            try:g.cache_inputs(cache,record,sha,target)
            except ValueError:return
            raise AssertionError('invalid cache preflight accepted')
        record,sha=write()
        assert len(g.cache_inputs(cache,record,sha,target))==2 # fixture parser *only*
        reject(record,'0'*64)
        record,sha=write({'build':'26C62'});reject(record,sha)
        record,sha=write({'root_code_sha256':'0'*64});reject(record,sha)
        record,sha=write(entries={g.MAIN:bundle.digest(main)});reject(record,sha)
        record,sha=write();sub.write_bytes(b'tampered fixture');reject(record,sha)
        sub.unlink();sub.symlink_to(main);reject(record,sha);sub.unlink()
        sub.write_bytes(b'synthetic subcache')
        base(b'/escape');record,sha=write();reject(record,sha)
        base(count=1025);record,sha=write();reject(record,sha)
        base(offset=2048);record,sha=write();reject(record,sha)
        base();record,sha=write(entries={g.MAIN:bundle.digest(main),sub.name:'not-a-hash'});reject(record,sha)
    print('Driver-contract cache preflight: 10 rejection paths, synthetic parser only, no Apple cache or real linked bundle')
if __name__=='__main__':check(Path(sys.argv[1]))
