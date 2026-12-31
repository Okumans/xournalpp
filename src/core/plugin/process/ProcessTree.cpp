#include "ProcessTree.h"

#ifdef G_OS_WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <array>    // for array
#include <atomic>   // for atomic
#include <cerrno>   // for errno, ESRCH
#include <csignal>  // for kill, signal

#include <unistd.h>  // for setsid
#ifdef __linux__
#include <sys/prctl.h>  // for prctl, PR_SET_PDEATHSIG
#endif
#endif

#ifdef G_OS_WIN32

namespace {
void setLimits(HANDLE job, DWORD flags) {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = flags;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
}
}  // namespace

ProcessTree::~ProcessTree() {
    if (job) {
        CloseHandle(job);
    }
}

void ProcessTree::prepare(GSubprocessLauncher*) {}

void ProcessTree::adopt(GSubprocess* process) {
    const char* identifier = g_subprocess_get_identifier(process);
    if (!identifier) {
        return;  // It has ended already
    }
    const auto pid = static_cast<DWORD>(g_ascii_strtoull(identifier, nullptr, 10));
    job = CreateJobObjectW(nullptr, nullptr);
    if (!job) {
        return;
    }
    // Windows closes the handles of a process which is gone, however it went
    setLimits(job, JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE);
    if (HANDLE handle = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, pid)) {
        AssignProcessToJobObject(job, handle);
        CloseHandle(handle);
    }
}

void ProcessTree::ask() {}

void ProcessTree::kill(GSubprocess* process) {
    if (job) {
        TerminateJobObject(job, 1);
    }
    g_subprocess_force_exit(process);
}

void ProcessTree::leaveAlone() {
    if (job) {
        setLimits(job, 0);
    }
}

void ProcessTree::forgetIfEmpty() {}

bool ProcessTree::mayRun() const {
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info{};
    return job && QueryInformationJobObject(job, JobObjectBasicAccountingInformation, &info, sizeof(info), nullptr) &&
           info.ActiveProcesses > 0;
}

void ProcessTree::killAllAfterCrash() noexcept {}

int ProcessTree::listed() noexcept { return 0; }

#else

namespace {
/// The groups, for the crash handler. A tree which finds no place is only without this net
std::array<std::atomic<pid_t>, 256> groups{};

/// Runs between fork and exec: only async-signal-safe calls
void childSetup(gpointer) {
    setsid();  // a group of its own, and no terminal to ask for a password on
    signal(SIGPIPE, SIG_DFL);
#ifdef __linux__
    // It is the thread which starts the program that is meant: the main thread, which ends with the application
    prctl(PR_SET_PDEATHSIG, SIGKILL);
#endif
}
}  // namespace

ProcessTree::~ProcessTree() { leaveAlone(); }

void ProcessTree::prepare(GSubprocessLauncher* launcher) {
    g_subprocess_launcher_set_child_setup(launcher, childSetup, nullptr, nullptr);
}

void ProcessTree::adopt(GSubprocess* process) {
    const char* identifier = g_subprocess_get_identifier(process);
    if (!identifier) {
        return;  // It has ended already
    }
    group = static_cast<pid_t>(g_ascii_strtoull(identifier, nullptr, 10));
    for (size_t i = 0; group > 0 && slot < 0 && i < groups.size(); ++i) {
        pid_t free = 0;
        if (groups[i].compare_exchange_strong(free, group)) {
            slot = static_cast<int>(i);
        }
    }
}

void ProcessTree::ask() {
    if (group > 0) {
        ::kill(-group, SIGTERM);
    }
}

void ProcessTree::kill(GSubprocess* process) {
    if (group > 0) {
        ::kill(-group, SIGKILL);
    }
    g_subprocess_force_exit(process);
}

void ProcessTree::leaveAlone() {
    if (slot >= 0) {
        groups[static_cast<size_t>(slot)].store(0);
        slot = -1;
    }
}

void ProcessTree::forgetIfEmpty() {
    if (group > 0 && ::kill(-group, 0) != 0 && errno == ESRCH) {
        leaveAlone();
        group = 0;
    }
}

bool ProcessTree::mayRun() const { return group > 0 && ::kill(-group, 0) == 0; }

void ProcessTree::killAllAfterCrash() noexcept {
    for (const auto& entry: groups) {
        if (const pid_t group = entry.load(); group > 0) {
            ::kill(-group, SIGKILL);
        }
    }
}

int ProcessTree::listed() noexcept {
    int count = 0;
    for (const auto& entry: groups) {
        count += entry.load() > 0;
    }
    return count;
}

#endif
