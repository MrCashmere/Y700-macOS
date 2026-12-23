// SPDX-License-Identifier: BSD-2-Clause-Patent
// Allow Sm8750Torch::setProperties from either root (kIOClientPrivilegeAdministrator)
// or the active local console user (kIOClientPrivilegeLocalUser), matching ErhaiBootMailbox.

extern "C" int _ZN12IOUserClient18clientHasPrivilegeEPvPKc(void *task, const char *priv);

extern "C" int y700_torch_has_privilege(void *task, const char *priv) {
    if (_ZN12IOUserClient18clientHasPrivilegeEPvPKc(task, priv) == 0) {
        return 0;
    }
    return _ZN12IOUserClient18clientHasPrivilegeEPvPKc(task, "local");
}
