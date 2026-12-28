// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
// Main-run-loop ownership of a deferred input handoff. A late callback from an
// older recipient must leave the *new* recipient and its pending taps alone.
typedef unsigned long long K1Epoch;
typedef struct { K1Epoch serial, current; } K1Queue;
static inline K1Epoch k1Begin(K1Queue *q) {
    if (q->current || q->serial == ~(K1Epoch)0) return 0;
    return q->current=++q->serial;
}
static inline int k1Current(const K1Queue *q,K1Epoch t) { return t && t==q->current; }
static inline void k1End(K1Queue *q) { q->current=0; }
static inline int k1MayRestore(int granted,int watching,int visible,int custom,int alive) {
    return granted && watching && visible && custom && alive;
}
