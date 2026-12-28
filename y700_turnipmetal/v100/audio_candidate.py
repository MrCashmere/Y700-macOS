# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""FC speaker volume rounding and six-amp re-probe; never program physical audio."""
import hashlib
import io
import json
import os
from pathlib import Path
import subprocess as sp
import tarfile
import tomllib
import strictlog
HERE=Path(__file__).resolve().parent
BASE='7fd1e81b41c9795f7cb82776fdac843db0c66813'
AUDIO='y700-macos/drivers/soc/audio'

def edit(s,a,b):
    if s.count(a)!=1:raise ValueError('unexpected FC audio source '+a[:45])
    return s.replace(a,b)

def stage(root,out):
    raw=sp.check_output(['git','-C',root,'archive',BASE,'--',AUDIO,
        'y700-macos/boards/erhai/board.toml','y700-macos/drivers/common/privilege',
        'y700-macos/tests/host-tests.toml'])
    out.mkdir()
    with tarfile.open(fileobj=io.BytesIO(raw)) as a:a.extractall(out,filter='data')
    audio=out/AUDIO
    p=audio/'OutputVolume.h';s=p.read_text()
    s=edit(s,' * the IOAudio2 range map published to the HAL (0.6 dB/step, transfer\n * function 0) and the PCM gain applied in ErhaiAudio::fill(). Raw 0 is',
               ' * the IOAudio2 range map published to the HAL (0.6 dB/step) and\n * PCM gain applied in ErhaiAudio::fill(). Raw 0 is')
    s=edit(s,'#define ERHAI_OUTPUT_VOLUME_Q15_ONE 32767',
        '#define ERHAI_OUTPUT_VOLUME_Q15_ONE 32767\n/* Same raw gain table; HAL square transfer puts slider center nearer -18 dB. */\n#define ERHAI_OUTPUT_VOLUME_TRANSFER 5')
    s=edit(s,'    return (int16_t)(((int32_t)sample * gain_q15) / ERHAI_OUTPUT_VOLUME_Q15_ONE);',
        '''    if (gain_q15 <= 0) return 0;
    if (gain_q15 >= ERHAI_OUTPUT_VOLUME_Q15_ONE) return sample;
    /* Magnitude-first nearest rounding, with the original maximum gain.
     * Both signed extremes are representable in int32_t, even before division. */
    const int32_t mag = sample < 0 ? -(int32_t)sample : sample;
    const int32_t q = (mag * gain_q15 + ERHAI_OUTPUT_VOLUME_Q15_ONE / 2) / ERHAI_OUTPUT_VOLUME_Q15_ONE;
    return (int16_t)(sample < 0 ? -q : q);''')
    s=edit(s,'number(d, "transfer function", 0, 32);','number(d, "transfer function", ERHAI_OUTPUT_VOLUME_TRANSFER, 32);')
    p.write_text(s)
    p=audio/'Aw88261.cpp';s=edit(p.read_text(),'bool ampsProbe() {\n    bool programmed=false;',
        'bool ampsProbe() {\n    // Begin a new six-device probe epoch, even after an earlier success.\n    identified=0;\n    bool programmed=false;')
    p.write_text(s)
    p=audio/'tests/output_volume.cpp';s=p.read_text()
    s=edit(s,'CHECK(dict->numbers["transfer function"] == 0);','CHECK(dict->numbers["transfer function"] == 5);')
    s=edit(s,'    CHECK(erhai_output_scale_sample(32767, erhai_output_volume_q15(0)) == 0);',
        '''    // Independent 64-bit oracle and all signed PCM16 values for every raw volume.
    for (int raw=0; raw<=100; ++raw) {
        const int32_t gain=erhai_output_volume_q15(raw);
        for(int sample=-32768;sample<=32767;++sample) {
            const int64_t product=int64_t(sample)*gain;
            const int64_t expected=product < 0 ? -((-product+16383)/32767) : (product+16383)/32767;
            CHECK(erhai_output_scale_sample(int16_t(sample),gain)==expected);
        }
    }
    for(int sample=-32768;sample<=32767;++sample) {
        CHECK(erhai_output_scale_sample(int16_t(sample),INT32_MIN)==0);
        CHECK(erhai_output_scale_sample(int16_t(sample),INT32_MAX)==sample);
    }
    std::puts("FC PCM16: 6619136 volume and 131072 invalid gain combinations PASS");
    CHECK(erhai_output_scale_sample(32767, erhai_output_volume_q15(0)) == 0);''')
    p.write_text(s)
    return audio

def exercise(audio,out):
    root=audio.parents[2]
    flags=['-std=c++17','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all']
    actual=(audio/'Aw88261.cpp').read_text()
    pos=actual.index('bool ampsProbe() {');end=actual.index('\nint ampsOff(void *)',pos)
    # Compile exact production function body. All calls to pin/register/I2C
    # transport are deterministic boundary mocks; they can never reach hardware.
    src=out/'amp-probe-host.cpp'
    src.write_text((HERE/'audio-probe.inc').read_text()+actual[pos:end]+'\n'+(HERE/'audio-probe-test.inc').read_text())
    cxx=os.environ.get('CXX','c++')
    sp.run([cxx,*flags,str(src),'-o',str(out/'amp-probe')],check=True)
    results={'amp-probe':strictlog.execute([str(out/'amp-probe')],out/'amp-probe.log')}
    results['amp-probe']['body_sha256']=hashlib.sha256(actual[pos:end].encode()).hexdigest()
    for x in tomllib.loads((root/'tests/host-tests.toml').read_text())['test']:
        n=x['name']
        if not n.startswith('audio-'):continue
        target=out/n;target.mkdir()
        results[n]=strictlog.execute(['bash','-eo','pipefail','-c',x['run']],out/(n+'.log'),cwd=root,
            env=dict(os.environ,OUT=str(target),PYTHONDONTWRITEBYTECODE='1'),timeout=180)
        print(n,results[n],flush=True)
    (out/'audio-suites.json').write_text(json.dumps(results,indent=2)+'\n')
    if any(r['status']!='PASS' for r in results.values()):raise RuntimeError('actual FC audio suite failed')
