# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026 chenyuhao0628 and contributors.
"""Adapt patch 02 at 83aa233d to the internal ABI-2 work loop."""
from display import GOP, ROOT, once, span


def queue():
    # Reuse the I ring operations under a private name. The external GOP
    # and cursor probe still include the original GopCompose.h.
    src = (ROOT/'y700-macos'/GOP.parent/'GopCompose.h').read_text()
    ring = src[src.index('template <typename Swap, unsigned N>\nstruct InFlight {'):
               src.index('// The copy thread takes the waiting job')]
    ring = once(ring, 'struct InFlight {', 'struct Queue {')
    ring = once(ring, '    uint32_t id = 0;', '''    uint32_t id = 0;
    bool cursorOnly = false;''')
    ring = once(ring, '    uint64_t start = 0;\n  };', '''    uint64_t start = 0;
    Entry() = default;
    Entry(Swap *s, uint32_t identifier, uint64_t sequence, uint64_t time, bool cursor)
      : swap(s), id(identifier), cursorOnly(cursor), serial(sequence), start(time) {}
  };
  static_assert(sizeof(Entry)==32 && __builtin_offsetof(Entry,id)==8 &&
                __builtin_offsetof(Entry,cursorOnly)==12 && __builtin_offsetof(Entry,serial)==16 &&
                __builtin_offsetof(Entry,start)==24);''')
    return once(ring, '  Entry entry[N];', '''  // Only the gated producer changes the ring. Never release a swap
  // while holding the copy lock or disturb the order of survivors.
  unsigned supersede(uint64_t taken, uint64_t through, Swap *(&out)[N])
  {
    unsigned removed=0, kept=0;
    for (unsigned i=0; i<count; ++i) {
      const auto &e=entry[(first+i)%N];
      if (e.cursorOnly && e.serial>taken && e.serial<=through && unmapped(e.swap))
        out[removed++]=e.swap;
      else
        entry[(first+kept++)%N]=e;
    }
    count=kept;
    return removed;
  }

  Entry entry[N];''')


def stage(src):
    preamble = '''class IOFence;
void y700CursorFence(IOFence *, IOReturn) __asm("__ZN7IOFence8completeEi");
void y700CursorDropped(IOMobileFramebufferLegacy *, bool)
    __asm("__ZN25IOMobileFramebufferLegacy19swap_complete_gatedEb");

namespace y700cursor {
static_assert(NATIVE_GOP_IOMFB_ABI==2 && kSwapLayerCount==4 && kCurrentSwap==8192 &&
              kSwapMainSurface==3336 && kSwapLayers==1144 && kSwapDropReasons==1164);
// mac17j IOMobileFramebufferLegacy::abort_swap_gated and surface_complete.
constexpr size_t kDma=3192, kFence=3304;
inline bool unmapped(IOMFBSwapIORequest *s)
{
    for (unsigned i=0; i<kSwapLayerCount; ++i) {
        if (at<void *>(s,kDma+8*i)) return false;
        if (i!=1 && (at<IOSurface *>(s,kSwapMainSurface+8*i) || at<IOFence *>(s,kFence+8*i))) return false;
    }
    return true;
}

// These requests already left the family queue. The panel overrides
// swap_layer_map with a no-op, so surface_complete must not unmap them.
// Retire only the request's cursor references. The family owns the
// request itself and dispatches notify_swap_done_gated with its ID.
inline void drop(IOMobileFramebufferLegacy *display, IOMFBSwapIORequest *s)
{
    at<uint32_t>(s,kSwapDropReasons) |= 1u;
    auto *&fence=at<IOFence *>(s,kFence+8);
    if (fence) {
        y700CursorFence(fence,kIOReturnSuccess);
        reinterpret_cast<OSObject *>(fence)->release();
        fence=nullptr;
    }
    auto *&surface=at<IOSurface *>(s,kSwapMainSurface+8);
    if (surface) {
        reinterpret_cast<OSObject *>(surface)->release();
        surface=nullptr;
    }
    at<IOMFBSwapIORequest *>(display,kCurrentSwap)=s;
    y700CursorDropped(display,false);
}

''' + queue() + '} // namespace y700cursor\n\n'
    mark = '// Swap info notifications held'
    src = once(src, mark, preamble+mark)
    src = once(src, 'gopcompose::InFlight<IOMFBSwapIORequest, 16> fInFlight;',
               'y700cursor::Queue<IOMFBSwapIORequest, 16> fInFlight;')
    mark = '    const uint64_t waitSerial = admission.waitSerial'
    src = once(src, mark, '''    IOMFBSwapIORequest *superseded[16];
    unsigned removed=0;
    if (fDefer==gopcompose::kDeferAlways && admission.hadJob && admission.offer==gopcompose::Offer::Merged &&
        (layers.mask&2u) && !fCopyStop && fPanelPower.canPresent() && (!fPowerPublished || fPowerPublishedOn) &&
        !__atomic_load_n(&fBootPending,__ATOMIC_ACQUIRE)) {
        const uint64_t taken=fBusy.serial>fDoneSerial ? fBusy.serial : fDoneSerial;
        removed=fInFlight.supersede(taken,admission.displaced.serial,superseded);
    }
''' + mark)
    src = span(src, '    if (wait && fInFlight.empty())', '    if (wait && admission.abortBusy)', '''    if (wait) {
        // A repeated hide can inherit an earlier wait but has no job of its own.
        const bool cursor=layers.mask==2u && admission.hadJob && fDefer==gopcompose::kDeferAlways &&
                          waitSerial==job.serial;
        fInFlight.push({swap,swapID,waitSerial,mach_absolute_time(),cursor});
        fPipe.pending=true;
    }
    fWaitSerial=fInFlight.empty()?0:fInFlight.front().serial;
    __atomic_store_n(&fInFlightCount,fInFlight.count,__ATOMIC_RELEASE);
''')
    return span(src, '    if (wait) {\n        fInFlight.push(', '    swap_complete_gated();', '''    for (unsigned i=0; i<removed; ++i) {
        y700cursor::drop(this,superseded[i]);
        ++fDropped;
    }
    at<IOMFBSwapIORequest *>(this,kCurrentSwap)=wait ? nullptr : swap;
    if (wait) return;
''')
