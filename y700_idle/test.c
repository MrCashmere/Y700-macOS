// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// The .inc files are generated from the actual patched SM8750 XNU sources for testing only.
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#ifdef REPORT_ONLY
extern int snprintf(char *, size_t, const char *, ...) __attribute__((format(printf, 3, 4)));
extern void *memcpy(void *, const void *, size_t);
extern void *memset(void *, int, size_t);
#else
#include <assert.h>
#include <stdio.h>
#include <string.h>
#endif

#define SM8750_PM_LEVELS 4
#define MAX_CPUS 8
#define SM8750_RPMH_RECORDS 0x48
#define os_atomic_load(ptr, order) __atomic_load_n(ptr, __ATOMIC_RELAXED)
struct sm8750_pm_state { const char *name; };
typedef struct { struct { uint32_t irq_ex_cnt; } cpu_stat; } cpu_data_t;
int sm8750_cpuidle_cur, sm8750_cpuidle_max, sm8750_llcc_island, sm8750_llcc_live_seen;
bool sm8750_cpuidle_pd, sm8750_osi;
uint32_t sm8750_latency_us, sm8750_llcc_live, sm8750_llcc_live_res, sm8750_llcc_live_bonus;
uint64_t sm8750_llcc_live_reads, sm8750_llcc_live_reserved;
int64_t sm8750_psci_version, sm8750_psci_suspend_features;
volatile uint32_t *sm8750_rpmh_stats;

#include "state.inc"
#ifdef REPORT_ONLY
extern unsigned ml_get_max_cpu_number(void);
extern cpu_data_t *cpu_datap(unsigned);
extern uint64_t sm8750_counter(void);
extern int sm8750_sleep_visible_level(void);
// Stand-in for the XNU initialization path to prevent folding all the readiness tests.
struct sm8750_idle_cpu *fixture_state(void) { return sm8750_idle; }
#include "ddr.inc"
#else
static unsigned max_cpu = 7, absent = MAX_CPUS;
static cpu_data_t cpus[MAX_CPUS];
static unsigned ml_get_max_cpu_number(void) { return max_cpu; }
static cpu_data_t *cpu_datap(unsigned i) { return i == absent ? NULL : &cpus[i]; }
static uint64_t sm8750_counter(void) { return 19200000; }
static int sm8750_sleep_visible_level(void) { return sm8750_cpuidle_max; }
#define sm8750_ddr_stats_capture capture
#include "ddr.inc"
#undef sm8750_ddr_stats_capture
static int reads, change;
static void sm8750_ddr_stats_capture(const volatile uint32_t *src, struct sm8750_ddr_stats_snap *out)
{
    capture(src, out);
    if (++reads != 2) return;
    switch (change) {
        case 1: out->valid = false; break;
        case 2: ++out->count; break;
        case 3: ++out->entries[0].name; break;
        case 4: ++out->entries[0].duration; break;
        case 5: ++out->entries[0].count; break;
    }
}
#endif

#include "report.inc"
#ifndef REPORT_ONLY
#define sm8750_cpuidle_format baseline
#include "baseline.inc"
#undef sm8750_cpuidle_format

static uint32_t page[4096 / 4];
static uint32_t *const ddr = page + SM8750_DDR_STATS_OFF / 4;
static char report[4096], original[4096];

static const char *sample(void)
{
    reads = 0;
    size_t n = baseline(original, sizeof(original));
    size_t m = sm8750_cpuidle_format(report, sizeof(report));
    assert(m >= n && m == strlen(report) && !memcmp(original, report, n));
    return report + n;
}

static void bounds(void)
{
    char buf[4097];
    for (unsigned i = 0; i < MAX_CPUS; ++i) {
        struct sm8750_idle_cpu *s = &sm8750_idle[i];
        cpus[i].cpu_stat.irq_ex_cnt = UINT32_MAX;
        s->ticks[0] = s->ticks[1] = s->ticks[2] = s->denied[2] = s->rejected[2] = UINT64_MAX;
    }
    ddr[1] = SM8750_DDR_STATS_MAX_MODES;
    for (unsigned i = 0; i < ddr[1] * 4; ++i) ddr[i + 2] = UINT32_MAX;
    for (size_t len = 0; len <= 4096; ++len) {
        memset(buf, '!', sizeof(buf));
        buf[0] = 0;
        size_t n = y700_idle_append(buf, len);
        assert((!n || n < len) && strlen(buf) == n && buf[len ? len : 1] == '!');
        if (n && strstr(buf, "ddr1 ")) assert(n >= 5 && !strcmp(buf + n - 5, " end\n"));
        if (len == 4096) assert(strstr(buf, "irq8 34359738360\nddr1 20 4294967295/4294967295/18446744073709551615"));
        memset(buf, '!', sizeof(buf));
        buf[0] = 0;
        n = y700_core_append(buf, len);
        assert((!n || n < len) && strlen(buf) == n && buf[len ? len : 1] == '!');
        if (n) assert(n >= 5 && !strcmp(buf + n - 5, " end\n"));
        if (len == 4096) assert(n > 0);
    }
    const char *large = sample();
    assert(strstr(large, "irq8 ") && strstr(large, "ddr1 20 ") && !strstr(large, "core3 "));
}

int main(void)
{
    static const struct sm8750_pm_state table[] = {{"wfi"}, {"ret"}, {"cl5"}, {"ss3"}};
    sm8750_cpuidle_max = 3;
    sm8750_llcc_live = 1;
    sm8750_rpmh_stats = page;
    ddr[0] = SM8750_DDR_STATS_MAGIC;
    ddr[1] = 1;
    ddr[2] = 7;
    ddr[3] = 8;
    ddr[4] = 9;
    ddr[5] = 1;
    for (unsigned i = 0; i < MAX_CPUS; ++i) {
        cpus[i].cpu_stat.irq_ex_cnt = i + 1;
        sm8750_idle[i].ready = true;
        sm8750_idle[i].table = table;
        sm8750_idle[i].ticks[0] = 2;
        sm8750_idle[i].ticks[1] = 3;
        sm8750_idle[i].ticks[2] = 4;
        sm8750_idle[i].denied[2] = 5;
        sm8750_idle[i].rejected[2] = 6;
    }
    const char *extra = sample();
    assert(reads == 2 && !strcmp(extra, "irq8 36\nddr1 1 7/8/4294967305 end\ncore3 19200000"
        " 1/2/3/4/5/6 2/2/3/4/5/6 3/2/3/4/5/6 4/2/3/4/5/6"
        " 5/2/3/4/5/6 6/2/3/4/5/6 7/2/3/4/5/6 8/2/3/4/5/6 end\n"));
    for (change = 1; change <= 5; ++change) {
        extra = sample();
        assert(reads == 2 && !strstr(extra, "ddr1 ") && strstr(extra, "core3 "));
    }
    change = 0;
    for (absent = 0; absent < MAX_CPUS; ++absent) assert(!*sample() && !reads);
    max_cpu = 6;
    assert(!*sample() && !reads);
    max_cpu = 7;
    sm8750_idle[7].ready = false;
    extra = sample();
    assert(strstr(extra, "ddr1 ") && !strstr(extra, "core3 "));
    sm8750_idle[7].ready = true;
    sm8750_rpmh_stats = NULL;
    assert(!strstr(sample(), "ddr1 ") && reads == 1);
    sm8750_rpmh_stats = page;
    ddr[0] = 0;
    assert(!strstr(sample(), "ddr1 ") && reads == 1);
    ddr[0] = SM8750_DDR_STATS_MAGIC;
    ddr[1] = 0;
    assert(!strstr(sample(), "ddr1 ") && reads == 1);
    ddr[1] = SM8750_DDR_STATS_MAX_MODES + 1;
    assert(!strstr(sample(), "ddr1 ") && reads == 1);
    bounds();
    puts("PASS report prefix, 8 CPUs, missing CPU, invalid and torn DDR, 0..4096 capacities (ASan+UBSan)");
}
#endif
