/*
 * Xournal++
 *
 * A task of the UI thread which waits while something else must not be interrupted
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <chrono>
#include <functional>

#include <glib.h>  // for gint64, gboolean

#include "util/raii/GSourceURef.h"

/**
 * request() runs the task at once if nothing is busy, else as soon as that is over, and after `maxDelay` in any case.
 * The end is found by asking again every `interval`: nothing has to report it, whatever way it ended.
 */
class PostponedWhileBusy {
public:
    PostponedWhileBusy(std::function<bool()> isBusy, std::function<void()> task,
                       std::chrono::milliseconds maxDelay = std::chrono::seconds(30),
                       std::chrono::milliseconds interval = std::chrono::milliseconds(100));
    PostponedWhileBusy(const PostponedWhileBusy&) = delete;
    PostponedWhileBusy& operator=(const PostponedWhileBusy&) = delete;

    /// A request while one is waiting changes nothing: it does not put off the deadline
    void request();
    /// Drops a waiting request
    void cancel();

private:
    gboolean poll();

    std::function<bool()> isBusy;
    std::function<void()> task;
    std::chrono::milliseconds maxDelay;
    std::chrono::milliseconds interval;
    gint64 deadline = 0;  ///< g_get_monotonic_time()
    xoj::util::GSourceURef timer;
};
