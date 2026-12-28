// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "BtBringup.h"

namespace y700::bt {
enum class FrameResult { Park, Complete, RadioDown };

// Do not release the endpoint's pending frame or command credit on a park.
// All non-cancellation failures require a fresh controller/session.
template<class Shim>
FrameResult finishFrame(Shim &shim, uint64_t &sent, int rc)
{
    if (rc == sm8750bt::kBtCancelled) return FrameResult::Park;
    if (rc != sm8750bt::kBtOk) return FrameResult::RadioDown;
    ++sent;
    shim.consumeForwarded();
    return FrameResult::Complete;
}
}
