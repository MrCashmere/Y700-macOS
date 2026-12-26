// SPDX-License-Identifier: BSD-2-Clause-Patent
// Adapted from noteDecodeErrors in Sm8750Dpu/DpuFlip.h, onepluspad-2pro-macos c5dee36.
// Included in the staged Flipper. Keep servicing SMMU faults in watch()
// even if this sample cannot confirm the two UBWC decoder states.
bool decoderUnreadable = false;
bool noteDecodeErrors(bool pendingTile = false)
{
    if (!current.flagsStride && !pendingTile) return true;
    if (path.count != 2) return false;
    uint32_t bits = 0, failed = 0;
    for (unsigned i=0; i<2; ++i) {
        const uint64_t reg = kMdp+kPipes[path.pipe[i].pipe].base+kUbwcError;
        const uint32_t status = hw.rd(reg);
        if (status == ~0u) {
            if (!decoderUnreadable) hw.note("Y700 UBWC panel status unavailable on VIG%u",i);
            decoderUnreadable = true;
            return false;
        }
        if (status & ~ubwc::kErrorClear) {
            bits |= status & ~ubwc::kErrorClear;
            failed |= 1u << i;
        }
    }
    decoderUnreadable = false;
    // Acknowledge only after both reads, preserving any error on a
    // readable peer for the next sample if either register was lost.
    if (!failed) return true;
    for (unsigned i=0; i<2; ++i)
        if (failed & (1u << i))
            hw.wr(kMdp+kPipes[path.pipe[i].pipe].base+kUbwcError,ubwc::kErrorClear);
    if (++st.decodeErrors <= 8 || st.decodeErrors % 1000 == 0)
        hw.note("compressed surface: decoder error %08x (%llu so far)",bits,(unsigned long long)st.decodeErrors);
    return true;
}
