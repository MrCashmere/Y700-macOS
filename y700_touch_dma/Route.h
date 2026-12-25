// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "Router.h"

// The worker owns both objects during a dispatch. Pass actual device members
// through typed accessors, never offsets or a reinterpreted InjectPoint array.
namespace y7source {
struct Core {
    static void *device(void *);
    static bool penBusy(void *);
    static void contacts(void *, const y7::Finger *, unsigned);
    static void deliver(void *, const void *);
    static int rotation(void *, uint64_t);
};
}
extern "C" {
void y7_contacts(void *, const y7::Finger *, unsigned, unsigned downs = 0, unsigned moves = 0,
                 unsigned unresolved = 0);
void y7_cancel(void *, const void *, bool lost = false);
int y7_configure(void *, uint64_t);
void *y7_descriptor(const uint8_t *, unsigned long, unsigned, void *);
}
