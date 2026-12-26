// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Worker-only state. The original request stays in Menu until its final
// result. A delayed stop neither consumes a candidate nor starts a new try.
enum class Cleanup { none, retime, video, close, mute };
enum class Candidate { requested, previous, fallback, done };
Cleanup cleanup=Cleanup::none;
Candidate resume=Candidate::requested;
uint32_t drainEpoch=0, drainSequence=0;
bool retryAfterDrain=false;

bool runModes(const y700dp::Reports &state, bool enable, uint32_t generation, unsigned attempt,
              erhaidpext::Timing &choice, const erhaidpext::Timing &previous, bool &fallback)
{
    auto current=[&] { return generation==__atomic_load_n(&epoch,__ATOMIC_ACQUIRE); };
    Candidate step=Candidate::requested;
    bool again=false, stopped=false;
    if (cleanup!=Cleanup::none) {
        const bool hub=enable && state.cable==servedCable && y700dp::mixed(state.port) &&
                       lease.lanes && lease.orientation==state.port.orientation && y700_dp_current();
        if (!current()) return false;
        if (hub && dock.shared && y700dock::loans.available() && cleanup!=Cleanup::close &&
            (cleanup==Cleanup::mute || state.reset || !state.port.hpd)) {
            choice={};
            cleanup=Cleanup::mute;
            if (!stopVideo()) return false;
            offline();
            draining=false;
            cleanup=Cleanup::none;
            stopped=true;
            if (!current()) return false;
        } else if (!enable || state.reset || state.cable!=servedCable || drainEpoch!=generation ||
                   !current() || cleanup==Cleanup::mute || !bridge.sameConnection() ||
                   (!lease.current(state.port) && !(hub && cleanup==Cleanup::close))) {
            // A new connection must drain the old one before binding.
            if (!current()) return false; // lease.current may have slept
            choice={};
            cleanup=Cleanup::none;
        } else {
            if (cleanup==Cleanup::close ? !drop() : !stopVideo(cleanup==Cleanup::retime || choice.id))
                return false;
            draining=false;
            cleanup=Cleanup::none;
            if (!current()) { choice={}; return false; }
            stopped=true;
            step=resume;
            again=retryAfterDrain;
            // A newer report has its own retry budget and can restart a
            // failed link. Do not charge the old result to the new report.
            if (step==Candidate::done && drainSequence!=state.sequence) step=Candidate::fallback;
        }
    }
    fallback=choice.id && step!=Candidate::requested;
    while (step!=Candidate::done) {
        const bool first=step==Candidate::requested;
        const auto timing=first ? choice : step==Candidate::previous ? previous : erhaidpext::Timing{};
        again=process(state.port,enable,first && state.reset,first && state.irq,
                      state.cable,generation,attempt,timing,stopped);
        stopped=false;
        if (next.count || !current()) break;
        if (cleanup!=Cleanup::retime) {
            fallback=choice.id!=0;
            if (!choice.id || step==Candidate::fallback) step=Candidate::done;
            else if (first && previous.id && dock.shared && choice==y700dp::entry(qhd8::target,choice.id))
                step=Candidate::previous;
            else step=Candidate::fallback;
        }
        if (draining) break;
    }
    if (current() && dock.paused && !draining && !next.count && !dock.stopSound()) {
        draining=true;
        cleanup=Cleanup::close;
        step=Candidate::done;
    }
    if (cleanup!=Cleanup::none) {
        resume=step;
        drainEpoch=generation;
        drainSequence=state.sequence;
        retryAfterDrain=again;
    }
    return again;
}
