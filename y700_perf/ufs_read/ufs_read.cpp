// SPDX-License-Identifier: BSD-2-Clause-Patent
// macOS random file reads. Q is a limit on synchronous callers, not a device queue measurement.
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <random>
#include <sys/mount.h>
#include <sys/stat.h>
#include <thread>
#include <time.h>
#include <unistd.h>
#include <vector>

namespace {
constexpr unsigned block = 4096;
constexpr unsigned seed = 700;

unsigned number(const char *arg) {
    unsigned v = 0;
    const auto end = arg + strlen(arg);
    auto r = std::from_chars(arg, end, v);
    return r.ec == std::errc{} && r.ptr == end ? v : 0;
}

bool unchanged(const struct stat &a, const struct stat &b) {
    return S_ISREG(b.st_mode) && a.st_dev == b.st_dev && a.st_ino == b.st_ino &&
           a.st_size == b.st_size && a.st_mtimespec.tv_sec == b.st_mtimespec.tv_sec &&
           a.st_mtimespec.tv_nsec == b.st_mtimespec.tv_nsec &&
           a.st_ctimespec.tv_sec == b.st_ctimespec.tv_sec && a.st_ctimespec.tv_nsec == b.st_ctimespec.tv_nsec;
}

int measure(int fd, const struct stat &initial, unsigned workers, unsigned count) {
    struct statfs fs{};
    struct stat current{};
    if (fstat(fd, &current) || !unchanged(initial, current) ||
        fstatfs(fd, &fs) || !(fs.f_flags & MNT_LOCAL)) {
        fputs("Require an unchanged local regular file\n", stderr);
        return 2;
    }
    if (fcntl(fd, F_NOCACHE, 1) || fcntl(fd, F_RDAHEAD, 0)) {
        perror("Cannot disable file caching/read-ahead");
        return 2;
    }

    // Generate the exact same request set for both queue depths before starting the clock.
    std::mt19937_64 random(seed);
    std::uniform_int_distribution<off_t> choose(0, current.st_size/block-1);
    std::vector<off_t> offsets(count);
    for (auto &offset : offsets) offset = choose(random) * block;
    std::vector<uint64_t> ns(count);
    std::vector<std::thread> threads;
    std::atomic<unsigned> errors{0};
    std::atomic<int> failure{0};
    std::mutex mutex;
    std::condition_variable gate;
    unsigned ready = 0;
    bool start = false;
    auto reader = [&](unsigned id) {
        alignas(block) unsigned char data[block]{};
        {
            std::unique_lock lock(mutex);
            ++ready;
            gate.notify_all();
            gate.wait(lock, [&] { return start; });
        }
        unsigned end = count*(id+1)/workers;
        for (unsigned i = count*id/workers; i < end && !errors.load(); ++i) {
            auto t = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
            const auto n = pread(fd, data, block, offsets[i]);
            if (n != block) {
                int expected = 0;
                failure.compare_exchange_strong(expected, n < 0 ? errno : EIO);
                ++errors;
                break;
            }
            ns[i] = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - t;
        }
    };

    std::unique_lock lock(mutex);
    try {
        for (unsigned i = 0; i < workers; ++i) threads.emplace_back(reader, i);
    } catch (const std::system_error &e) {
        fprintf(stderr, "Worker creation failed: %s\n", e.what());
        ++errors;
    }
    gate.wait(lock, [&] { return ready == threads.size(); });
    auto cpuStart = clock_gettime_nsec_np(CLOCK_PROCESS_CPUTIME_ID);
    auto begin = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    start = true;
    lock.unlock();
    gate.notify_all();
    for (auto &thread : threads) thread.join();
    auto elapsed = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - begin;
    auto cpu = clock_gettime_nsec_np(CLOCK_PROCESS_CPUTIME_ID) - cpuStart;
    const auto samples = std::count_if(ns.begin(), ns.end(), [](uint64_t n) { return n > 0; });
    if (fstat(fd, &current) || !unchanged(initial, current)) {
        fputs("File changed during measurement\n", stderr);
        ++errors;
    }
    if (!errors && (!elapsed || samples != count)) ++errors;
    printf("{\"block_bytes\":%u,\"file_bytes\":%lld,\"workers\":%u,\"seed\":%u,"
           "\"planned\":%u,\"samples\":%ld,\"errors\":%u,\"errno\":%d,\"nocache\":true",
           block, initial.st_size, workers, seed, count, long(samples), errors.load(), failure.load());
    if (errors) {
        puts("}");
        return 1;
    }
    std::sort(ns.begin(), ns.end());
    auto percentile = [&](unsigned p) { return ns[(count*p+99)/100-1] / 1e3; };
    printf(",\"elapsed_s\":%.9f,\"iops\":%.3f,\"p95_us\":%.3f,\"p99_us\":%.3f,\"cpu_pct\":%.3f}\n",
           elapsed/1e9, count*1e9/elapsed, percentile(95), percentile(99), 100.0*cpu/elapsed);
    return 0;
}
}  // namespace

int main(int argc, char **argv) {
    unsigned q = argc >= 3 ? number(argv[2]) : 0;
    unsigned count = argc == 4 ? number(argv[3]) : 65536;
    if (argc > 4 || (q != 1 && q != 16) || count < 1024 || count > 1048576) {
        fputs("usage: ufs-read FILE 1|16 [samples 1024..1048576]\n", stderr);
        return 2;
    }
    struct stat st{};
    // Reject special files before open. Recheck type and identity on the actual descriptor.
    if (lstat(argv[1], &st) || !S_ISREG(st.st_mode) || st.st_size < 16*block ||
        st.st_size % block || st.st_blocks < st.st_size/512) {
        fputs("Require a non-sparse regular test file, 4 KiB aligned and at least 64 KiB\n", stderr);
        return 2;
    }
    int fd = open(argv[1], O_RDONLY | O_NOFOLLOW_ANY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) { perror("Cannot open test file"); return 2; }
    int result = measure(fd, st, q, count);
    close(fd);
    return result;
}
