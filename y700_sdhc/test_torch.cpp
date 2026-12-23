// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cstdio>
#include <cstring>

extern "C" int y700_torch_has_privilege(void *task, const char *priv);

struct Caller {
    bool admin;
    bool local;
    unsigned calls;
};

extern "C" int _ZN12IOUserClient18clientHasPrivilegeEPvPKc(void *task, const char *priv) {
    auto &caller = *static_cast<Caller *>(task);
    if (++caller.calls == 1) {
        assert(std::strcmp(priv, "administrator") == 0);
        return caller.admin ? 0 : 1;
    }
    assert(caller.calls == 2 && std::strcmp(priv, "local") == 0);
    return caller.local ? 0 : 2;
}

int main() {
    for (int i = 0; i < 4; ++i) {
        Caller caller{bool(i & 1), bool(i & 2), 0};
        const int rc = y700_torch_has_privilege(&caller, "administrator");
        assert(rc == (caller.admin || caller.local ? 0 : 2));
        assert(caller.calls == (caller.admin ? 1U : 2U));
    }
    puts("PASS torch policy: administrator or local console user");
}
