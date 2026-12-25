// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
// XNU osfmk/kern/sched_prim.h, bsd/sys/vnode_internal.h and
// libkern/libkern/crypto/sha2.h. These symbols are imports of the I core.
// Corecrypto's ccdigest_ctx_decl for SHA-256 stores counters, a 32-byte
// state and one 64-byte block. Reserve two aligned blocks, opaque to us.
#include <kern/sched_prim.h>
#include <sys/vnode.h>
struct alignas(16) SHA256_CTX { unsigned char storage[128]; };
extern "C" {
kern_return_t clear_wait(thread_t, wait_result_t);
vfs_context_t vfs_context_kernel(void);
void SHA256_Init(SHA256_CTX *);
void SHA256_Update(SHA256_CTX *, const void *, size_t);
void SHA256_Final(void *, SHA256_CTX *);
}
