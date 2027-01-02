# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Replay the actual staged service poll with the prior FC IOKit host fixture."""
import os
from pathlib import Path
import subprocess as sp
import stage

def execute(thermal, cxx, flags, env, legacy):
    srcroot=stage.ROOT/"y700_turnipmetal"
    # Pin the old fixture's extraction boundaries. The production bodies
    # (readConnectors, poll, publishThermalPressure) are compiled directly.
    out=thermal.parent
    old_source=(out/"Sm8750Thermal.before.cpp").read_text()
    new_source=(thermal/"Sm8750Thermal.cpp").read_text()
    results={}
    for tag,source in (("before",old_source),("after",new_source)):
        d=out/("service-"+tag);d.mkdir()
        def part(first,last):
            i=source.index(first)
            return source[i:source.index(last,i)]
        (d/"Connector.inc").write_text(part("struct ConnectorReading {","void halt(")+part('extern "C" int sm8750_thermal_connector(', 'extern "C" void sm8750_cpu_input_boost('))
        (d/"Reader.inc").write_text(part("void Sm8750Thermal::readConnectors()","void Sm8750Thermal::applyClassPolicy()").replace("Sm8750Thermal::",""))
        controls=part("constexpr unsigned kThermalPeriodMs","uint64_t nowUs(")
        controls+=part("uint64_t rateTicks(","void setArray(")
        controls+='void initRates() {\n'+part("    publishRate(&upRateLimitUs,","    for (auto *oid : controls)")+'}\n'
        (d/"Controls.inc").write_text(controls)
        methods=part("    envelope::GpuVote gpuVote{};","    int publishedThermalState")
        methods+=part("void Sm8750Thermal::publishThermalPressure(","void Sm8750Thermal::scaleCpu(")
        methods+=part("void Sm8750Thermal::poll()","void Sm8750Thermal::cleanup()")
        methods+='void resetPressure() {\n'+part("    if (gpuVote.acceptedKhz) gpuCeiling(0);","    cleanup();\n    IOService::stop")
        (d/"Poll.inc").write_text(methods.replace("Sm8750Thermal::","")+'}\n')
        # Add a generic property sink to the pre-existing host fixture
        # without changing its trip/cooling assertions, and call its tests.
        fixture=(srcroot/"test_thermal.cpp").read_text()
        def once(old,new):
            nonlocal fixture
            if fixture.count(old)!=1: raise ValueError("unexpected host fixture")
            fixture=fixture.replace(old,new)
        once('#include "ThermalEnvelope.h"','#include "ThermalEnvelope.h"\n#include "FcTelemetry.h"\n#include <map>\n#include <string>')
        once('    void removeProperty(const char *key) { assert(!strcmp(key,"usb2-connector-mC")); ++removed; }',
             '    std::map<std::string,uint64_t> registry;\n    void removeProperty(const char *key) { if(!strcmp(key,"usb2-connector-mC")) ++removed; registry.erase(key); }')
        once('    void setProperty(const char *name,uint64_t v,unsigned) {',
             '    void setProperty(const char *name,uint64_t v,unsigned) { registry[name]=v;')
        # New regression: same actual FC service methods in both executables.
        once('int main() {','''int main() {
    Service dev;
    dev.tm[0]={true,750}; dev.tm[1]={true,650}; dev.tm[2]={true,540};
    dev.tick(100);
    assert(dev.registry.at("hottest-cpu-deci-c")==750);
    assert(dev.registry.at("gpu-temp-deci-c")==540);
    dev.tm[0].base=false; dev.tm[2].base=false;
    dev.tm[1].temp=615; dev.tick(200);
    printf("regression-peak=%s gpu=%s\\n",
           dev.registry.count("hottest-cpu-deci-c") ? "present" : "missing",
           dev.registry.count("gpu-temp-deci-c") ? "present" : "missing");
    dev.tm[1].base=false; dev.tick(300);
    printf("all-withdrawn-peak=%s\\n",dev.registry.count("hottest-cpu-deci-c") ? "present" : "missing");
    dev.tm[0]={true,630};dev.tm[1]={true,600};dev.tm[2]={true,551};
    dev.tick(400);
    assert(dev.registry.at("hottest-cpu-deci-c")==630);
    assert(dev.registry.at("gpu-temp-deci-c")==551);
''')
        (d/"fixture.cpp").write_text(fixture)
        exe=d/"fixture"
        # Original test_poll.inc resides in srcroot; make its generated
        # Controls.inc in the current service extraction first in -I.
        cmd=[*cxx,*flags,"-pthread","-I",str(d),"-I",str(srcroot),"-I",str(Path(legacy)/"drivers/common/include"),str(d/"fixture.cpp"),"-o",str(exe)]
        sp.run(cmd,check=True)
        p=sp.run([exe],capture_output=True,text=True,check=True,timeout=45,env=env)
        (d/"test.log").write_text(p.stdout+p.stderr)
        expected=(("regression-peak=present gpu=present","all-withdrawn-peak=present") if tag=="before" else
                  ("regression-peak=missing gpu=missing","all-withdrawn-peak=missing"))
        if not all(line in p.stdout for line in expected): raise RuntimeError(f"unexpected {tag} service result")
        if "PASS staged elden trips" not in p.stdout or "PASS staged poll:" not in p.stdout:
            raise RuntimeError("legacy FC protection checks did not complete")
        results[tag]=dict(regressions=list(expected),legacy_protection="PASS",log=str((d/"test.log").relative_to(out)))
    return results
