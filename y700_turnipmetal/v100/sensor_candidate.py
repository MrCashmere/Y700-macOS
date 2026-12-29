# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Notification-driven source discovery for the actual FC guarded sensor worker."""
import io
import json
import os
from pathlib import Path
import shutil
import subprocess as sp
import tarfile
import tomllib
import strictlog
HERE=Path(__file__).parent
BASE='7fd1e81b41c9795f7cb82776fdac843db0c66813'
UP=tomllib.loads((HERE / 'inputs.toml').read_text())['system']['commit']
SENSOR='y700-macos/drivers/soc/sensors'
def one(s,a,b):
    if s.count(a)!=1:raise ValueError('unrecognized FC sensor source '+a[:55])
    return s.replace(a,b)
def stage(root,system,out):
    paths=(SENSOR,'y700-macos/drivers/common/include','y700-macos/drivers/soc/power/Sm8750Power/QcomQrtr.c',
      'y700-macos/drivers/soc/power/Sm8750Power/QcomQrtr.h','y700-macos/drivers/board/erhai/backlight',
      'y700-macos/boards/erhai/board.toml','y700-macos/tests/host-tests.toml')
    src=sp.check_output(['git','--no-replace-objects','-C',root,'archive',BASE,'--',*paths])
    out.mkdir()
    with tarfile.open(fileobj=io.BytesIO(src)) as a:a.extractall(out,filter='data')
    sensors=out/SENSOR
    # Darwin's stdlib.h already declares wait(2). Rename only the fixture
    # callback and keep the production SsrOps field and its signature.
    lifecycle = sensors / 'tests/lifecycle.c'
    body = one(lifecycle.read_text(), 'static void wait(', 'static void fixture_wait(')
    lifecycle.write_text(one(body, '.wait=wait}', '.wait=fixture_wait}'))
    d=sensors/'Sm8750Sensors'
    ref=sp.check_output(['git','--no-replace-objects','-C',system,'show',UP+':drivers/soc/sensors/Sm8750Sensors/SensorsWatch.h'],text=True)
    if 'gIOFirstPublishNotification' not in ref or '"erhai-keyboard-attached"' not in ref:raise ValueError('upstream publication contract changed')
    fixture=sp.check_output(['git','--no-replace-objects','-C',system,'show',UP+':drivers/common/include/tests/display_follow_fixture.h'])
    (sensors/'tests/display_follow_fixture.h').write_bytes(fixture)
    shutil.copyfile(HERE/'FcSensorWake.h',d/'FcSensorWake.h')
    p=d/'Sm8750Sensors.cpp';s=p.read_text()
    s=one(s,'#include "SensorsFaultObserve.h"','#include "SensorsFaultObserve.h"\n#include "FcSensorWake.h"')
    start=s.index('// The services whose properties are the streams\' conditions, found by class:')
    end=s.index('  OSDictionary *matching = IOService::serviceMatching(w.cls);',start)
    s=s[:start]+'''// FC retains all current lookup/provider fallbacks, guard and property
// reads. Publication only advances its worker's next bounded lookup.
struct Watched {
  const char *cls;
  bool keyboard;
  IOService *service = nullptr;
  IONotifier *interest = nullptr, *discoveryNotifier = nullptr;
  bool discoveryStarted = false;
  fc_sensor::Discovery discovery{};
};
Watched gDisplay = {"NativeGopDisplay", false}, gKeyboard = {"ErhaiKeyboard", true};

// Notifications only request work: no sensor access, rail or service changes.
IOReturn conditionChanged(void *target, void *, UInt32 type, IOService *, void *arg, vm_size_t)
{
  const auto *w = static_cast<const Watched *>(target);
  if (type == kIOMessageServicePropertyChange &&
      (!w || !w->keyboard || fc_sensor::neededKeyboardProperty(arg)))
    wake(&gMainEvents, kEvConditions);
  return kIOReturnSuccess;
}

bool conditionPublished(void *target, void *, IOService *service, IONotifier *)
{
  if (service) {
    static_cast<Watched *>(target)->discovery.published();
    wake(&gMainEvents, kEvConditions);
  }
  return true;
}

void beginConditionDiscovery(Watched &w)
{
  if (w.discoveryStarted) return;
  w.discoveryStarted = true;
  OSDictionary *matching = IOService::serviceMatching(w.cls);
  if (matching) {
    w.discoveryNotifier = IOService::addMatchingNotification(
        gIOFirstPublishNotification, matching, conditionPublished, &w, nullptr);
    matching->release();
  }
}
void finishConditionDiscovery(Watched &w)
{
  if (w.discoveryNotifier) {
    w.discoveryNotifier->remove();
    w.discoveryNotifier = nullptr;
  }
}

IOService *watched(Watched &w, uint64_t now)
{
  if (w.service) return w.service;
  beginConditionDiscovery(w);
  if (!w.discovery.due(now)) return nullptr;
'''+s[end:]
    s=one(s,'w.interest = w.service->registerInterest(gIOGeneralInterest, conditionChanged, nullptr, nullptr);',
             'w.interest = w.service->registerInterest(gIOGeneralInterest, conditionChanged, &w, nullptr);\n    finishConditionDiscovery(w);')
    p.write_text(s)
    return p

def exercise(sensors,out,cxx):
    root=sensors.parents[2]
    manifest=tomllib.loads((root/'tests/host-tests.toml').read_text())['test']
    results={}
    for name in ('sensors-lifecycle','sensors-als-stream','sensors-rotate-host','sensors-core-host'):
        recipe,=[x['run'] for x in manifest if x['name']==name]
        dest=out/name;dest.mkdir()
        r=strictlog.execute(['bash','-eo','pipefail','-c',recipe],out/(name+'.log'),cwd=root,
              env=dict(os.environ,OUT=str(dest)),timeout=180)
        results[name]=r
        print(name,r,flush=True)
        (out/'sensor-suites.json').write_text(json.dumps(results,indent=2)+'\n')
    # These are exact generated FC watcher member/notification functions;
    # only IOKit publish transport and the main wake primitive are fixtures.
    s=(sensors/'Sm8750Sensors/Sm8750Sensors.cpp').read_text()
    start=s.index('struct Watched {');end=s.index('IOService *watched(Watched &w,',start)
    (out/'actual-sensor-watch.inc').write_text(s[start:end])
    args=[cxx,'-std=c++20','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
         '-I',sensors/'tests','-I',sensors/'Sm8750Sensors','-I',out,HERE/'sensor-wake-test.cpp','-o',out/'sensor-wake']
    build=strictlog.execute(args,out/'sensor-wake-build.log')
    name='sensor-notify-discovery'
    results[name]=strictlog.execute([out/'sensor-wake'],out/(name+'.log')) if build['status']=='PASS' else build
    print(name,results[name],flush=True)
    (out/'sensor-suites.json').write_text(json.dumps(results,indent=2)+'\n')
    if any(r['status']!='PASS' for r in results.values()):raise RuntimeError('FC sensor suite failed')
