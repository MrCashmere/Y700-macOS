// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "K1Handoff.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    K1Queue q={0,0}; K1Epoch a=k1Begin(&q);
    assert(k1Current(&q,a) && !k1Begin(&q));
    k1End(&q); K1Epoch b=k1Begin(&q);
    assert(b!=a && !k1Current(&q,a) && k1Current(&q,b));
    for(unsigned m=0;m<32;m++)
        assert(!!k1MayRestore(m&1,m&2,m&4,m&8,m&16)==(m==31));
    k1End(&q); q.serial=~(K1Epoch)0;
    assert(!k1Begin(&q) && !k1Current(&q,0));
    puts("PASS K1 stale recipient, 32 visibility/permission/liveness combinations, exhaustion; no event posted");
}
