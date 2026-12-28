# SPDX-License-Identifier: LicenseRef-MITNC-1.0
from pathlib import Path
from tempfile import TemporaryDirectory
import reference_legacy_metal as r

def check():
    lock=Path(__file__).parent/'coverage/legacy-Cargo.lock'
    with TemporaryDirectory(prefix='fc-legacy-contract-') as scratch:
        d=Path(scratch);log=d/'log'
        good=''.join('test '+n+' ... ok\n' for n in sorted(r.UNHELD))+'test result: ok. 5 passed; 0 failed; 0 ignored; 0 measured; 0 filtered out; finished in 0s\n'
        for name,text,want in [
            ('exact',good,'PASS'),
            ('renamed',good.replace(next(iter(r.UNHELD)),'other::same_count'),'FAIL'),
            ('ignored',good.replace('0 ignored','1 ignored'),'FAIL'),
            ('duplicated',good.replace(sorted(r.UNHELD)[0],sorted(r.UNHELD)[1]),'FAIL'),
            ('failed',good.replace(' ... ok',' ... FAILED',1),'FAIL'),
            ('zero',good.split('test result:')[0]+'test result: ok. 0 passed; 0 failed; 0 ignored; 0 measured;','FAIL')]:
            log.write_text(text)
            assert r.validate_tests(log,{'status':'PASS'},r.UNHELD,[5])['status']==want,name
        cache=d/'cargo-home';(cache/'registry/cache/fake').mkdir(parents=True)
        try:r.cache_identity(cache,lock);raise AssertionError('empty cache accepted')
        except ValueError:pass
        (cache/'registry/cache/fake/ash-0.38.0+1.3.281.crate').write_bytes(b'wrong')
        try:r.cache_identity(cache,lock);raise AssertionError('wrong cache checksum accepted')
        except ValueError:pass
    print('Legacy replay contract: exact names + five rejection paths + empty/wrong cache PASS; synthetic receipt parser tests only')
if __name__=='__main__':check()
