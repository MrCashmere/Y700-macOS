// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
extern "C" void *IOLockAlloc(void);
extern "C" void IOLockFree(void *);
extern "C" void IOLockLock(void *);
extern "C" void IOLockUnlock(void *);

// Board drivers live for the lifetime of the kernel. Different modules use
// different locks. Allocate on first use, including concurrent first probes.
struct Guard {
    void *lock;
    explicit Guard(void *&shared) : lock(__atomic_load_n(&shared,__ATOMIC_ACQUIRE)) {
        if (!lock) {
            void *fresh=IOLockAlloc();
            if (!fresh)return;
            if (__atomic_compare_exchange_n(&shared,&lock,fresh,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
                lock=fresh;
            else IOLockFree(fresh);
        }
        IOLockLock(lock);
    }
    ~Guard(){ if(lock)IOLockUnlock(lock); }
    Guard(const Guard&)=delete;
    Guard& operator=(const Guard&)=delete;
};
