# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Optional offline collection link against the prebuilt native objects."""
import json, runpy, sys, shutil, subprocess, tempfile
from pathlib import Path
import overlay
sys.path.insert(0,str(overlay.here.parent/'y700_dual'))
import board

with tempfile.TemporaryDirectory() as tmp:
    w=Path(tmp).resolve()
    for folder in ('builder','driver-inputs','native-kexts','persistent-kexts'):
        shutil.copytree(overlay.work/folder,w/folder)
    k=w/'native-kexts'
    # The SE5 arbiter is provided by the earlier DWC3 module.
    board.dwc(w,k)
    overlay.apply(k)
    dsp=k/'ErhaiAdsp'
    subprocess.run(['bash',overlay.here/'build.sh',dsp],check=True)
    lst=dsp/'objects.json'
    lst.write_text(json.dumps(json.loads(lst.read_text())+['/build/native-kexts/ErhaiAdsp/Y700Accessory.o']))
    collection=overlay.repo/'tools/build-support/collection.py'
    link=runpy.run_path(str(collection))['main']
    mods=list(link.__globals__['MODULES'])
    idx=mods.index('ErhaiAdsp')+1
    mods[idx:idx]=['ErhaiAudio','ErhaiAudioOutput','ErhaiBacklight','Sm8750Dpu']
    link.__globals__['MODULES']=tuple(mods)
    sys.argv=[str(collection),str(w),'--persistent-data']
    try: link()
    except BaseException:
        print((w/'collection-persistent.log').read_text()[-2000:])
        raise
    kc=(w/'kernelcollection-persistent.bin').read_bytes()
    for tag in (b'Y700 PTN3222',b'Y700 FSA4480',b'ADC1/ADC2 and DEC0/DEC1 active',b'USB-C Headphones',b'AMIC2 ADC2 SWR_MIC5 DEC0'):
        assert tag in kc,tag
    print('PASS Y700 audio/USB kernel collection',len(kc))
