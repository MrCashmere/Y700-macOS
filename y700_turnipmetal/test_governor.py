# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Run the registered-callback cases with the staged governor and the elden service."""
from pathlib import Path
import subprocess as sp
import tempfile

import tm03
from display import once


def model(d, sanitizer='address,undefined'):
    tests = d/'tests'
    source = (tests/'envelope_governor.cpp').read_text()
    # Its zone tests assume the original board. The pinned unmodified suite
    # still runs separately. Here take the callback fixture and every one
    # of its call sites with the same bandwidth sink and OPP tables.
    setup = source[:source.index('// What erhai_gpu_levels_khz returns')]
    # Interleave a peer event at the exact point a callback waits for its
    # domain guard. The admission and lock checks in the source still run.
    fixture = (tests/'registered_callbacks.inc').read_text()
    fixture = once(fixture, 'struct IOSimpleLock {', '''void (*beforeGuard)(), (*afterGuard)(), (*afterSample)(), (*beforeWrite)();
void fire(void (*&hook)()) {
    if (auto fn=hook) { hook=nullptr; fn(); }
}
struct IOSimpleLock { std::mutex gate;''')
    fixture = once(fixture, '    CHECK(!lock->held);', '''    fire(beforeGuard);
    lock->gate.lock();
    fire(afterGuard);
    CHECK(!lock->held);''')
    fixture = once(fixture, '{ IOSimpleLockUnlock(lock); }', '{ IOSimpleLockUnlock(lock); lock->gate.unlock(); }')
    fixture = once(fixture, '    return clockNow;', '    fire(beforeWrite);\n    return clockNow;')
    # These hooks affect only the registered host fixture. Capture a value
    # first so the interleaved publisher really arrives after sampling.
    callbacks = (d/'SchedulerCallbacks.inc').read_text()
    callbacks = once(callbacks, 'return tracker.domainDemandKhz(', 'const auto sampled = tracker.domainDemandKhz(')
    callbacks = once(callbacks, 'ceiling, d);', 'ceiling, d);\n    fire(afterSample);\n    return sampled;')
    (tests/'Contended.inc').write_text(callbacks)
    fixture = once(fixture, '#include "../SchedulerCallbacks.inc"', '#include "Contended.inc"')
    setup += fixture
    setup += source[source.index('}  // namespace\n\nextern "C" void sm8750_bandwidth'):source.index('int main()')]
    calls = [line for line in source.splitlines() if line.startswith('    registered_callbacks::test')]
    assert len(calls) == 9
    (tests/'Registered.inc').write_text(setup + 'void registeredTests() {\n' + '\n'.join(calls) + '\n}\n')
    service = (d/'Sm8750Thermal.cpp').read_text()
    defaults = service[service.index('int interactiveFloorMode ='):service.index('bool lowPower =')]
    defaults += service[service.index('uint64_t rateTicks('):service.index('int config SYSCTL_HANDLER_ARGS {')]
    defaults += 'void apply() {\n    registered_callbacks::interactiveFloorMode = interactiveFloorMode;\n'
    defaults += service[service.index('    publishRate(&upRateLimitUs,'):service.index('    for (auto *oid : controls)')]
    (tests/'Defaults.inc').write_text(defaults + '}\n')
    stop = service[service.index('::stop(IOService *provider) {'):]
    restore = stop[stop.index('    for (unsigned d ='):stop.index('    if (gpuVote.acceptedKhz)')]
    init = service[service.index('        const uint32_t initKhz ='):service.index('        char name[48];',
                   service.index('        const uint32_t initKhz ='))]
    reset = service[service.index('        tracker = {};'):service.index('    }\n    return true;',
                    service.index('        tracker = {};'))]
    (tests/'Lifecycle.inc').write_text('void restore() {\n'+restore+'}\nvoid restart(unsigned d) {\n'+init+reset+'}\n')
    scale = service[service.index('void Sm8750Thermal::scaleCpu('):service.index('    // Time at each level:')]
    (tests/'Scale.inc').write_text(scale.replace('Sm8750Thermal::','') + '    (void)coolingState;\n}\n')
    flags = ['-std=c++20', '-O1', '-Wall', '-Wextra', '-Werror', '-pthread',
             '-fsanitize='+sanitizer, '-fno-sanitize-recover=all', '-I', d, '-I', tests,
             '-I', tm03.COMMON/'include', '-I', tm03.ROOT/'y700_perf/policy']
    sp.run(['clang++', *flags, tm03.HERE/'test_governor.cpp', '-o', d/'test_governor'], check=True)
    sp.run([d/'test_governor'], check=True, timeout=45)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp)/'tm03'
        tm03.stage(out)
        model(out/'thermal')
