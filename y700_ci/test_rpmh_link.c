// SPDX-License-Identifier: BSD-2-Clause-Patent
// Independent C observer of the wire words consumed by the pinned kernel.
#include "Sm8750RpmhVote.h"
#include <assert.h>
#include <stddef.h>
#include <stdint.h>

_Static_assert(sizeof(struct sm8750_rpmh_cmd) == 12 && offsetof(struct sm8750_rpmh_cmd, addr) == 0 &&
               offsetof(struct sm8750_rpmh_cmd, data) == 4 && offsetof(struct sm8750_rpmh_cmd, wait) == 8, "RPMh command ABI");

volatile uint32_t sm8750_rpmh_drv2_owner;
static unsigned remaining, mask;
static int status;

void prepare_vote(unsigned n, unsigned bits, int error)
{
    assert(!remaining);
    remaining = n;
    mask = bits;
    status = error;
}

int sm8750_rpmh_write_batch(uint32_t state, const struct sm8750_rpmh_cmd *batch, uint32_t count)
{
    assert(state == 0 && remaining && count == remaining);
    for (unsigned i = 0; i < count; ++i) {
        assert(batch[i].addr == 0x30004u + 4*i && batch[i].data == 31-i);
        assert(batch[i].wait == ((mask >> i) & 1));
    }
    remaining = 0;
    return status;
}

void verify_vote(void) { assert(!remaining && !sm8750_rpmh_drv2_owner); }
