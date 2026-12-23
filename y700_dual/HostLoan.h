// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "ControllerLoan.h"
#include "PortRole.h"

namespace sm8750usbhost {
// A held controller can still be owned by xHCI. Never query its SMMU or
// spin on an expired debounce deadline when begin() would reject a loan.
inline bool y700LoanAvailable(const ControllerLoan &loan) {
    return !loan.latched &&
           (loan.phase == LoanPhase::idle || loan.phase == LoanPhase::device);
}

inline void y700Returned(ControllerLoan &loan, RoleSwitch &rs, LoanEnd reason,
                         bool stopped, bool reclaimed) {
    loan.returned(stopped, stopped, reclaimed);
    const bool safe = loan.phase == LoanPhase::device;
    rs.done(SwitchAction::toDevice, safe);
    // A confirmed role swap can leave the partner physically attached.
    // Only a completed, non-diagnostic return allows a second host session.
    if (safe && !loan.diagnostic && reason == LoanEnd::role) {
        loan.disconnected();
        rs.failedThisConnection = false;
    } else if (!safe || loanEndBars(reason)) {
        rs.failedThisConnection = true;
    }
}
} // namespace sm8750usbhost
