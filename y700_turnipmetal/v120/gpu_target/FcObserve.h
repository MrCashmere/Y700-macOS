// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>
namespace fc120gpu {
enum class Phase { BeforeCommit, AfterCommit, AfterReportedPresent };
enum class Callback { NotRegistered, Missing, Once, Duplicate, WrongIdentity };
struct Frame {
    const uint64_t sequence, drawable;
    const Phase phase;
    bool commitReturned=false, registered=false, completed=false;
    double reportedPresent=0;
    std::atomic<unsigned> calls{0}, wrong{0};
    // The atomic callback never retains the drawable. A new frame object is
    // created on every acquisition, including when a pool reuses drawableID.
    void note(uint64_t identity) {
        if (identity!=drawable) wrong.fetch_add(1,std::memory_order_relaxed);
        calls.fetch_add(1,std::memory_order_release);
    }
    bool observed() const {return std::isfinite(reportedPresent) && reportedPresent>0;}
    Callback result() const {
        const unsigned n=calls.load(std::memory_order_acquire);
        if (wrong.load(std::memory_order_relaxed)) return Callback::WrongIdentity;
        if (!registered) return n ? Callback::WrongIdentity : Callback::NotRegistered;
        return !n ? Callback::Missing : n==1 ? Callback::Once : Callback::Duplicate;
    }
};
}
