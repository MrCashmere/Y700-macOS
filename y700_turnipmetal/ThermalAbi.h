// SPDX-License-Identifier: BSD-2-Clause-Patent
// LP64 views of the fields used by c5dee36, absent from Kernel.framework.
// apple-oss-distributions/xnu ac9718fb1af618d5ce8678d0dc6e8a58f252216f
// osfmk/{kern/kern_types.h,arm/machine_routines.h,arm/cpu_topology.h}.
// Unused slots and tails are opaque. Nothing here implements a kernel call.
#pragma once
#include <stddef.h>
#include <stdint.h>

// The SDK's raw OIDs have no automatic registration (bsd/sys/sysctl.h).
#ifndef SYSCTL_NODE_MANUAL
#define SYSCTL_NODE_MANUAL SYSCTL_NODE
#define SYSCTL_OID_MANUAL SYSCTL_OID
#endif

#ifndef SCHED_PERFCONTROL_CALLBACKS_VERSION_5
enum perfcontrol_event { QUANTUM_EXPIRY = 1, THREAD_GROUP_UPDATE = 2,
                         PERFCONTROL_ATTR_UPDATE = 3, CONTEXT_SWITCH = 10, IDLE = 11 };
enum perfcontrol_class {
    PERFCONTROL_CLASS_IDLE = 1, PERFCONTROL_CLASS_KERNEL, PERFCONTROL_CLASS_REALTIME,
    PERFCONTROL_CLASS_BACKGROUND, PERFCONTROL_CLASS_UTILITY, PERFCONTROL_CLASS_NONUI,
    PERFCONTROL_CLASS_UI, PERFCONTROL_CLASS_ABOVEUI, PERFCONTROL_CLASS_USER_INITIATED,
};
struct perfcontrol_cpu_counters;
struct perfcontrol_thread_data {
    uint32_t energy;
    perfcontrol_class perfctl_class;
    uint64_t ids[2], scheduling_latency_at_same_basepri;
    void *group, *perfctl_state;
    uint64_t flags[2];
};
constexpr unsigned long SCHED_PERFCONTROL_CALLBACKS_VERSION_5 = 5;
struct sched_perfcontrol_callbacks {
    unsigned long version, unused[8];
    void (*csw)(perfcontrol_event, uint32_t, uint64_t, uint32_t, perfcontrol_thread_data *,
                perfcontrol_thread_data *, perfcontrol_cpu_counters *, uint64_t *);
    void (*state_update)(perfcontrol_event, uint32_t, uint64_t, uint32_t, perfcontrol_thread_data *, uint64_t *);
    unsigned long tail[5];
};
extern "C" void sched_perfcontrol_register_callbacks(sched_perfcontrol_callbacks *, unsigned long);
extern "C" void sched_perfcontrol_inherit_recommendation_from_tg(perfcontrol_class, boolean_t);
#endif

#ifndef CPU_TOPOLOGY_VERSION
struct alignas(8) ml_topology_cpu {
    unsigned cpu_id;
    uint32_t phys_id;
    uint8_t unused[120];
};
struct ml_topology_info {
    unsigned version, num_cpus, unused[4];
    ml_topology_cpu *cpus;
};
extern "C" const ml_topology_info *ml_get_topology_info();
#endif

static_assert(sizeof(perfcontrol_thread_data)==64 && offsetof(perfcontrol_thread_data,perfctl_class)==4 &&
              offsetof(perfcontrol_thread_data,scheduling_latency_at_same_basepri)==24 &&
              offsetof(perfcontrol_thread_data,perfctl_state)==40);
static_assert(QUANTUM_EXPIRY==1 && PERFCONTROL_CLASS_IDLE==1 && PERFCONTROL_CLASS_REALTIME==3 &&
              PERFCONTROL_CLASS_BACKGROUND==4 && PERFCONTROL_CLASS_UTILITY==5 && PERFCONTROL_CLASS_UI==7 &&
              PERFCONTROL_CLASS_ABOVEUI==8 && PERFCONTROL_CLASS_USER_INITIATED==9);
static_assert(sizeof(sched_perfcontrol_callbacks)==128 && offsetof(sched_perfcontrol_callbacks,csw)==72 &&
              offsetof(sched_perfcontrol_callbacks,state_update)==80);
static_assert(offsetof(ml_topology_info,num_cpus)==4 && offsetof(ml_topology_info,cpus)==24 &&
              sizeof(ml_topology_cpu)==128 && offsetof(ml_topology_cpu,cpu_id)==0 && offsetof(ml_topology_cpu,phys_id)==4);
