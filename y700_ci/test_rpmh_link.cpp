// SPDX-License-Identifier: BSD-2-Clause-Patent
// Use the kernel-facing paths with host memory. Any direct controller IO is a failure.
#ifdef VIDEO_FIRST
#include "VideoRpmh.h"
#include "CameraRpmh.h"
#else
#include "CameraRpmh.h"
#include "VideoRpmh.h"
#endif
#include "Sm8750Rpmh.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

extern "C" void prepare_vote(unsigned, unsigned, int);
extern "C" void verify_vote();

int main() {
    namespace cam = sm8750camera;
    namespace video = sm8750video::rpmh;
    cam::Rsc camera{};
    cam::VrmResult rail{};
    cam::RpmhCmd lens[3];
    video::Cmd codec[4];
    video::TcsResult frame{};
    bool stuck[sm8750video::kRscActiveTcs] = {};
    struct NoDevice {} ops;
    Sm8750RpmhIo bus = {nullptr, [](void *, uint32_t) -> uint32_t { std::abort(); },
                       [](void *, uint32_t, uint32_t) { std::abort(); }, [](void *, unsigned) { std::abort(); }};
    Sm8750RpmhResult response{};
    Sm8750RpmhCmd gpu[16];
    for (unsigned i = 0; i < 16; ++i) {
        // Synthetic ARC commands with distinct aligned addresses and data.
        gpu[i] = {0x30004u + i*4, 31-i};
        if (i < 4) codec[i] = {gpu[i].addr, gpu[i].data};
        if (i < 3) lens[i] = {gpu[i].addr, gpu[i].data};
    }
    for (int error : {0, 6, 49, 1}) {
        prepare_vote(3, 7, error);
        int rc = cam::rpmhSend(camera, {}, lens, 3, rail);
        assert(rc == (error == 0 ? 0 : error == 6 ? -16 : error == 49 ? -60 : -5));
        assert(rail.done == (error == 0));
        verify_vote();
        for (unsigned mask = 1; mask < 16; ++mask) {
            prepare_vote(4, mask, error);
            rc = video::send(ops, codec, 4, mask, stuck, &frame);
            assert(rc == (error ? sm8750video::kErrRpmh : sm8750video::kOk));
            assert(frame.step == (error ? video::kTcsProgram : video::kTcsDone));
            verify_vote();
        }
        for (unsigned mask : {1u, 0x5555u, 0x8000u, 0xffffu}) {
            prepare_vote(16, mask, error);
            rc = Sm8750RpmhWriteActive(&bus, gpu, 16, mask, &response);
            assert(rc == (error == 0 ? 0 : error == 6 ? -16 : error == 49 ? -110 : -5));
            verify_vote();
        }
    }
    // No vote is armed. The C observer rejects any unexpected submission.
    assert(cam::rpmhSend(camera, {}, lens, 4, rail) == -22);
    assert(video::send(ops, codec, 5, 1, stuck, &frame) == sm8750video::kErrArgument);
    assert(video::send(ops, codec, 4, 16, stuck, &frame) == sm8750video::kErrArgument);
    assert(Sm8750RpmhWriteActive(&bus, gpu, 17, 1, &response) == Sm8750RpmhArgument);
    assert(Sm8750RpmhWriteActive(&bus, gpu, 16, 1u << 16, &response) == Sm8750RpmhArgument);
    verify_vote();
    std::puts("PASS active RPMh ABI, camera, video and GPU writes, 80 replies and five invalid requests");
}
