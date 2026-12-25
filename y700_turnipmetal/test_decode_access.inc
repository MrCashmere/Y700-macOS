// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Run the staged VT decoder's two copy paths with the caller's actual
// layout checks and a mock descriptor writer. No physical mapping needed.
namespace decode_test {
using sm8750video::native::Frame;
namespace contract = sm8750video::vtcontract;
constexpr int kBadData=-12909, kNoMemory=-12904;
struct Session {
    struct Tile { contract::Placement at{0,0,320,240,0,0}; Caller surface; };
    int error = 0, native = 0;
    unsigned zcFrames = 0, delivered = 0;
    Frame frame;
};
static void failure(Session *s, unsigned, int error) { s->error = error; }
static unsigned copies;
static bool copyToDescriptor(const Frame &, const contract::Surface &, IOMemoryDescriptor *,
                             uint64_t, const contract::Placement * = nullptr) {
    assert(fakeiosurface::locks == 1 && !fakeiosurface::unlocks);
    ++copies;
    return true;
}

#include "DecodeCopies.inc"

static unsigned releases;
static int sm8750_video_native_frame_release_ext(int rc, Frame *, unsigned iova, int slot, bool requeue) {
    assert(!iova && slot==-1 && !requeue && !fakeiosurface::unlocks);
    ++releases;
    return rc;
}
static void emitFrame(Session *s, int err, uint8_t *) {
    assert(!err && !fakeiosurface::live && fakeiosurface::unlocks==1);
    ++s->delivered;
}
static void direct(Fault f, int rc) {
    using namespace fakeiosurface;
    Session session;
    Session *s=&session;
    s->native=rc;
    struct { Caller surface; } zr;
    uint8_t zcUuid[16]={};
    fault=f;
    locks=unlocks=releases=0;
    assert(resolve(ownerTask,7,zr.surface) && lock(zr.surface,kLockWrite));
    do {
#include "DecodeDirect.inc"
    } while (false);
    assert(!live && !zr.surface.surface && locks==1 && unlocks==1 && releases==1);
    const unsigned good=!rc && f==Fault::none;
    assert(s->delivered==good && s->zcFrames==good);
    assert(s->error==(rc ? rc : good ? 0 : kBadData));
}

static void run() {
    using namespace fakeiosurface;
    IOMemoryDescriptor memory;
    Frame frame;
    frame.memory = &memory;
    frame.length = frame.layout.bytes;
    memory.len = frame.length;
    std::vector<uint8_t> data(frame.length);
    frame.cpu = data.data();
    for (bool tile : {false, true}) {
        for (Fault f : {Fault::none, Fault::lock, Fault::unlock, Fault::complete}) {
            Session s;
            Session::Tile target;
            assert(resolve(ownerTask, 7, target.surface));
            fault=f;
            locks=unlocks=prepared=completed=copies=0;
            const bool ok=tile ? copyTile(&s,frame,target) : copyFrame(&s,frame,target.surface);
            assert(ok==(f==Fault::none) && !!s.error==!ok && !target.surface.locked);
            release(target.surface);
            assert(!live && prepared==1 && completed==1);
            assert(copies==unsigned(f!=Fault::lock) && copies==locks && copies==unlocks);
        }
    }
    for (int rc : {0,-99}) {
        direct(Fault::none,rc);
        direct(Fault::unlock,rc);
    }
    fault=Fault::none;
    puts("PASS VT zero-copy delivery requires VPU release and IOSurface unlock");
    puts("PASS VT frame and tile copy, denied writer lock, unlock and descriptor completion failures");
}
}
