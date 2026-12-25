# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Run the real staged loan decisions against the power-key registry lookup."""
from pathlib import Path
import subprocess as sp
import sys
from unittest.mock import patch

here = Path(__file__).resolve().parent
dual = here.parent/'y700_dual'
sys.path[:0] = [str(dual), str(here.parent/'y700_turnipmetal')]
import host_build
from dock_sleep import host_source, once


def test(out):
    # Reuse the board's loan harness. Only intercept the compiler boundary.
    class Staged(Exception):
        pass

    def staged(source, obj, includes):
        assert source == out/'Y700Host.cpp'
        raise Staged()

    try:
        with patch.object(host_build, 'kernel', staged):
            host_build.build(out, out)
    except Staged:
        pass
    else:
        raise RuntimeError("host compiler was not reached")
    original = (host_build.host/'Sm8750UsbHost.cpp').read_text()
    guarded = host_source((out/'Y700Host.cpp').read_text())
    for name, s in [('r2', original), ('r3', guarded)]:
        a = s.index('    const bool detached = session.follow(')
        b = s.index('    if (gLive.active && nowMs() >= gLive.nextPoll)', a)
        (out/(name+'.inc')).write_text(s[a:b])
    assert 'self->setProperty("sm8750-usbhost-role", roleName(v.role.role));' in guarded
    assert guarded.index('publishPort(self,') < guarded.index('const bool detached = session.follow(')
    start = guarded.index('bool Sm8750UsbHost::start(')
    assert guarded.index('registerService();', start) < guarded.index('kernel_thread_start(', start)
    policy = (here/'DockPolicy.inc').read_text()
    lookup = policy[policy.index('bool docked()'):policy.rindex('}')]
    s = (dual/'test_loan.cpp').read_text()
    s = once(s, '    void *self=nullptr;', '''
    Manager *self=this;
    static constexpr bool kOSBooleanTrue=true, kOSBooleanFalse=false;
    bool loanGuard=false, publishedHost=false;
    void setProperty(const char *key, bool value) {
        assert(!strcmp(key,"Y700HostSleepGuard"));
        assert(value ? gLoan.phase==LoanPhase::starting : gLoan.phase==LoanPhase::device);
        loanGuard=value;
    }
    bool dockProperty(const char *service, const char *key, const char *role) {
        if (strcmp(service,"Sm8750UsbHost")) return false; // USB-only dock
        if (role) return !strcmp(key,"sm8750-usbhost-role") && !strcmp(role,"host") && publishedHost;
        return !strcmp(key,"Y700HostSleepGuard") && loanGuard;
    }
''' + lookup)
    step = '        const auto v=portView(w);'
    s = once(s, step, step+'\n        publishedHost=!strcmp(roleName(v.role.role),"host");')
    s = once(s, '        if (ask==kAskRelease)', '''        assert(legacy || loanGuard);
        if (ask==kAskRelease)''')
    s = once(s, '    assert(m.gLive.active && !m.reclaims);', '''    assert(m.gLive.active && !m.reclaims);
    assert(!m.publishedHost && m.session.host && m.docked());''')
    s = once(s, '    m.host(); // confirmed role swap', '''    assert(!m.docked());
    m.host(); // confirmed role swap''')
    s = once(s, '        unsigned queries=f.domains;', '''        assert(!f.publishedHost && f.docked());
        unsigned queries=f.domains;''')
    s = once(s, '        assert(f.cancels==', '''        assert(!f.loanGuard);
        assert(f.cancels==''')
    (out/'model.cpp').write_text('#include <cstring>\n'+s)
    sp.run(['/usr/bin/clang++', '-std=c++17', '-O1', '-Wall', '-Wextra', '-Werror',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
            '-I', out, '-I', dual, '-I', host_build.host, '-I', host_build.usb,
            '-I', host_build.drivers/'common/include', '-I', host_build.drivers/'common/smmu',
            '-I', host_build.power/'Sm8750Power', out/'model.cpp', '-o', out/'test_host'], check=True)
    sp.run([out/'test_host'], check=True)
    print('PASS USB-only dock guard through stale role, release, held return and confirmed reclaim')


if __name__ == '__main__':
    test(Path(sys.argv[1]))
