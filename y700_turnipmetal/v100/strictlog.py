# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""A zero test exit must not hide recoverable sanitizers; retain the complete log."""
from pathlib import Path
import os
import re
import subprocess as sp
import time

DIAG=re.compile(rb'(?:==\d+==)?ERROR: (?:AddressSanitizer|LeakSanitizer|ThreadSanitizer|MemorySanitizer)|SUMMARY: (?:UndefinedBehaviorSanitizer|AddressSanitizer|LeakSanitizer|ThreadSanitizer|MemorySanitizer)|(?:^|:\d+:\d+:\s+)runtime error:',re.M)


def inspect(path,rc):
    with path.open('rb') as f: hits=sum(bool(DIAG.search(line)) for line in f)
    return dict(status='FAIL' if rc or hits else 'PASS',exit=rc,sanitizer_lines=hits)


def execute(argv,log,env=None,cwd=None,timeout=7200):
    start=time.monotonic()
    # Lock the policy independently of inherited recoverable UBSan defaults.
    settings=dict(os.environ if env is None else env)
    u=settings.get('UBSAN_OPTIONS','')
    settings['UBSAN_OPTIONS']=':'.join(x for x in [u,'halt_on_error=1'] if x)
    with log.open('xb') as f:
        try:
            proc=sp.run(argv,stdout=f,stderr=sp.STDOUT,env=settings,cwd=cwd,timeout=timeout)
            rc=proc.returncode
        except sp.TimeoutExpired:
            f.write(b'\nTIMEOUT: suite exceeded its time budget\n');rc=124
    result=inspect(log,rc);result['seconds']=round(time.monotonic()-start,3)
    return result
