/*
 * Xournal++
 *
 * A program of a plugin together with all it starts, and that they do not outlive the application
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <gio/gio.h>  // for GSubprocess, GSubprocessLauncher

#ifdef G_OS_WIN32
#include <glib.h>  // for gpointer
#else
#include <sys/types.h>  // for pid_t
#endif

/**
 * A process group on Linux and macOS, a job object on Windows
 */
class ProcessTree final {
public:
    ProcessTree() = default;
    ProcessTree(const ProcessTree&) = delete;
    ProcessTree& operator=(const ProcessTree&) = delete;
    ~ProcessTree();

    /// Makes the program of this launcher one whose tree adopt() can take
    static void prepare(GSubprocessLauncher* launcher);
    /// Right after the start, while the program is surely still the one with this identifier
    void adopt(GSubprocess* process);
    /// Ends the program and all it started, at once
    void kill(GSubprocess* process);

private:
#ifdef G_OS_WIN32
    gpointer job = nullptr;  ///< A HANDLE
#else
    pid_t group = 0;
#endif
};
