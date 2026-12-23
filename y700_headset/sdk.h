// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <kern/task.h>
extern "C" int task_get_platform_binary(task_t);
#include <kern/locks.h>
extern "C" boolean_t lck_mtx_try_lock(lck_mtx_t *);
extern "C" void lck_rw_done(lck_rw_t *);
