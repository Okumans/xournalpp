#include "ProcessTree.h"

#ifdef G_OS_WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <csignal>  // for kill, signal

#include <unistd.h>  // for setsid
#endif

#ifdef G_OS_WIN32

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
    if (HANDLE handle = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, pid)) {
        AssignProcessToJobObject(job, handle);
        CloseHandle(handle);
    }
}

void ProcessTree::kill(GSubprocess* process) {
    if (job) {
        TerminateJobObject(job, 1);
    }
    g_subprocess_force_exit(process);
}

#else

namespace {
/// Runs between fork and exec: only async-signal-safe calls
void childSetup(gpointer) {
    setsid();  // a group of its own, and no terminal to ask for a password on
    signal(SIGPIPE, SIG_DFL);
}
}  // namespace

ProcessTree::~ProcessTree() = default;

void ProcessTree::prepare(GSubprocessLauncher* launcher) {
    g_subprocess_launcher_set_child_setup(launcher, childSetup, nullptr, nullptr);
}

void ProcessTree::adopt(GSubprocess* process) {
    if (const char* identifier = g_subprocess_get_identifier(process)) {  // nullptr if it has ended already
        group = static_cast<pid_t>(g_ascii_strtoull(identifier, nullptr, 10));
    }
}

void ProcessTree::kill(GSubprocess* process) {
    if (group > 0) {
        ::kill(-group, SIGKILL);
    }
    g_subprocess_force_exit(process);
}

#endif
