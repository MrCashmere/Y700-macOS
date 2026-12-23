// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <CommonCrypto/CommonDigest.h>
#include <libproc.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <charconv>
#include <string>

namespace perf {
constexpr char binary[] = "/Library/PrivilegedHelperTools/local.y700.power";
constexpr char config[] = "/Library/LaunchDaemons/local.y700.power.plist";
constexpr char service[] = "system/local.y700.power";
constexpr char oldSHA[] = "7fea06557b34a07339c68d8464d405a577980831a93ecc3034322ac2f58cf1b1";
constexpr char plistSHA[] = "90821f7e99f683953e6b45d605b60c9748918ddddbb11bed9c37238f510b96c8";

// Only accept direct fields from this system job. Do not log launchd output.
inline int jobPID(std::string_view text) {
    auto field = [text](std::string_view name) -> std::string_view {
        std::string key = "\n\t" + std::string(name) + " = ";
        auto pos = text.find(key);
        if (pos == text.npos || text.find(key, pos + 1) != text.npos) return {};
        pos += key.size();
        return text.substr(pos, text.find('\n', pos) - pos);
    };
    if (text.find("system/local.y700.power = {\n") != 0 ||
        field("state") != "running" || field("path") != config ||
        field("program") != binary) return -1;
    auto pid = field("pid");
    if (pid.empty()) return -1;
    int value = 0;
    auto end = pid.data() + pid.size();
    auto parsed = std::from_chars(pid.data(), end, value);
    return parsed.ec == std::errc() && parsed.ptr == end && value > 1 ? value : -1;
}

enum class Command { Inspect, Stop, Resume };
inline bool launch(Command action, std::string *output = nullptr) {
    const bool inspect = action == Command::Inspect;
    const char *args[] = {"/bin/launchctl",
        inspect ? "print" : action == Command::Stop ? "kill" : "kickstart",
        action == Command::Stop ? "SIGTERM" : service,
        action == Command::Stop ? service : nullptr, nullptr};
    const char *env[] = {"PATH=/usr/bin:/bin:/usr/sbin:/sbin", "LC_ALL=C", nullptr};
    int pipefd[2];
    if (inspect && (!output || pipe(pipefd))) return false;
    pid_t child = -1;
    posix_spawn_file_actions_t acts;
    bool init = !posix_spawn_file_actions_init(&acts);
    bool ok = init && (!inspect ||
        (!posix_spawn_file_actions_addclose(&acts, pipefd[0]) &&
         !posix_spawn_file_actions_adddup2(&acts, pipefd[1], STDOUT_FILENO) &&
         !posix_spawn_file_actions_addclose(&acts, pipefd[1]))) &&
        !posix_spawn(&child, args[0], &acts, nullptr, const_cast<char **>(args), const_cast<char **>(env));
    if (init) posix_spawn_file_actions_destroy(&acts);
    if (inspect) {
        close(pipefd[1]);
        char chunk[1024];
        while (ok) {
            auto n = read(pipefd[0], chunk, sizeof(chunk));
            if (!n) break;
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 || output->size() + n > 65536) { ok = false; break; }
            output->append(chunk, n);
        }
        close(pipefd[0]);
    }
    if (child <= 0) return false;
    int status = 0;
    pid_t ret;
    do { ret = waitpid(child, &status, 0); } while (ret < 0 && errno == EINTR);
    return ok && ret == child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

inline bool trustedDir(const char *path) {
    struct stat s{};
    return !lstat(path, &s) && S_ISDIR(s.st_mode) && s.st_uid == 0 && !(s.st_mode & 022);
}
struct File {
    int fd = -1;
    File() = default;
    File(const File &) = delete;
    ~File() { if (fd >= 0) close(fd); }
    bool same(const char *path) const {
        struct stat a{}, b{};
        return !fstat(fd, &a) && !lstat(path, &b) && S_ISREG(b.st_mode) &&
            b.st_uid == 0 && !(b.st_mode & 022) && b.st_nlink == 1 &&
            a.st_ino == b.st_ino && a.st_dev == b.st_dev;
    }
    bool digest(const char *sha) const {
        struct stat s{};
        if (fstat(fd, &s) || s.st_size < 1 || s.st_size > 1024*1024) return false;
        std::vector<unsigned char> bytes(s.st_size);
        if (pread(fd, bytes.data(), bytes.size(), 0) != s.st_size) return false;
        unsigned char hash[CC_SHA256_DIGEST_LENGTH];
        CC_SHA256(bytes.data(), static_cast<CC_LONG>(bytes.size()), hash);
        char actual[2 * CC_SHA256_DIGEST_LENGTH + 1]{};
        for (size_t i = 0; i < sizeof(hash); ++i) snprintf(actual + 2*i, 3, "%02x", hash[i]);
        return !strcmp(sha, actual);
    }
    bool verify(const char *path, const char *sha) {
        fd = open(path, O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK);
        return fd >= 0 && same(path) && digest(sha);
    }
};
struct Legacy {
    File exe, plist;
    bool sameFiles() const { return exe.same(binary) && plist.same(config); }
    bool verifiedRunning() {
        if (!trustedDir("/Library/PrivilegedHelperTools") || !trustedDir("/Library/LaunchDaemons") ||
            !exe.verify(binary, oldSHA) || !plist.verify(config, plistSHA)) return false;
        std::string info;
        if (!launch(Command::Inspect, &info)) return false;
        int pid = jobPID(info);
        struct proc_bsdinfo b{};
        char path[PROC_PIDPATHINFO_MAXSIZE]{};
        if (pid < 2 || proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &b, sizeof(b)) != sizeof(b) ||
            b.pbi_ppid != 1 || b.pbi_uid || proc_pidpath(pid, path, sizeof(path)) <= 0 ||
            strcmp(path, binary) || !sameFiles()) return false;
        // An unlocked executable denotes an inactive or incompatible service.
        if (!flock(exe.fd, LOCK_EX|LOCK_NB)) { release(); return false; }
        return errno == EWOULDBLOCK;
    }
    bool requestStop() const { return !stop && sameFiles() && launch(Command::Stop); }
    bool acquire() const {
        for (unsigned tick = 0; tick < 100; ++tick) {
            if (!flock(exe.fd, LOCK_EX|LOCK_NB)) return true;
            if (errno != EWOULDBLOCK && errno != EINTR) return false;
            usleep(100000);
        }
        return false;
    }
    void release() const { flock(exe.fd, LOCK_UN); }
    bool resume() const { return sameFiles() && exe.digest(oldSHA) && plist.digest(plistSHA) && launch(Command::Resume); }
};
}
