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
 * A process group on Linux and macOS, a job object on Windows.
 *
 * The programs run when the application is gone, so three things end them then:
 * on Linux the kernel kills the program (not what it started) when Xournal++ is gone in any way; on Linux and macOS the
 * crash handler kills the whole groups (killAllAfterCrash()); Windows ends a job with the last handle to it.
 *
 * On Windows the program is put into the job after it has started: what it starts before that is not part of the tree.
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
    /// Asks the program and all it started to end: the signal TERM. Windows has nothing like it
    void ask();
    /// Ends the program and all it started, at once
    void kill(GSubprocess* process);
    /// The program ended by itself: what it left running, a viewer for example, is left alone from now on
    void leaveAlone();
    /**
     * Once the program has ended: when nothing is left of its group, the system may give the number to a program of
     * others, so it is not used any more. To be asked now and then. A job of Windows is no number and needs nothing
     */
    void forgetIfEmpty();
    /// Whether something of it may still run
    bool mayRun() const;

    /// Ends every tree there is. Only what a signal handler may do: it is for the crash of the application
    static void killAllAfterCrash() noexcept;
    /// How many trees killAllAfterCrash() would end. For the tests
    static int listed() noexcept;

private:
#ifdef G_OS_WIN32
    gpointer job = nullptr;  ///< A HANDLE
#else
    pid_t group = 0;
    int slot = -1;  ///< Of the list for the crash handler
#endif
};
