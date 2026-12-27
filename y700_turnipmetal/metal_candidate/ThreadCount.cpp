// SPDX-License-Identifier: BSD-2-Clause-Patent
// Darwin counterpart of counting /proc/self/task in backend_test.cpp.
#include <libproc.h>
#include <unistd.h>
#include <cstdlib>

size_t liveTestThreads() {
    proc_taskinfo task{};
    if (proc_pidinfo(getpid(), PROC_PIDTASKINFO, 0, &task, sizeof task) != sizeof task || task.pti_threadnum <= 0)
        std::abort();
    return size_t(task.pti_threadnum);
}
