/*
 * Xournal++
 *
 * Running the main loop from a test
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>

#include <glib.h>

namespace xoj::test {

namespace detail {
/// While it exists, a blocking iteration returns at least every few milliseconds, also when nothing happens
class WakeUp {
public:
    WakeUp(): id(g_timeout_add(5, +[](gpointer) -> gboolean { return G_SOURCE_CONTINUE; }, nullptr)) {}
    ~WakeUp() { g_source_remove(id); }
    WakeUp(const WakeUp&) = delete;
    WakeUp& operator=(const WakeUp&) = delete;

private:
    guint id;
};
}  // namespace detail

/**
 * Runs the main loop until the condition holds, for `seconds` at most, and returns what the condition said last.
 *
 * The condition is asked only after what was pending has been dispatched (also when it holds from the start), so it
 * does not see a half done update. Sleeps while there is nothing to do, and also sees what another thread changed.
 * For what is expected to happen; the limit only ends a test that would otherwise hang.
 */
inline bool waitFor(const std::function<bool()>& condition, double seconds = 5) {
    constexpr int BATCH = 100;  // A source that is always ready must not keep the condition from being asked
    const gint64 end = g_get_monotonic_time() + static_cast<gint64>(seconds * G_USEC_PER_SEC);
    const detail::WakeUp wakeUp;
    while (true) {
        for (int i = 0; i < BATCH && g_main_context_iteration(nullptr, false); ++i) {}
        const bool holds = condition();
        if (holds || g_get_monotonic_time() >= end) {
            return holds;
        }
        g_main_context_iteration(nullptr, true);
    }
}

/**
 * Runs the main loop for this long: layouts, frame clock ticks, timeouts and idles. Only for what a condition cannot
 * say, such as giving something that must not happen the time to happen. Otherwise use waitFor().
 *
 * On a slow machine redrawing may take all of that time, and idles come after it: what was posted until then is waited
 * for, a few seconds at most.
 */
inline void runMainLoop(int milliseconds = 150) {
    const gint64 end = g_get_monotonic_time() + static_cast<gint64>(milliseconds) * 1000;
    const detail::WakeUp wakeUp;
    while (g_get_monotonic_time() < end) {
        g_main_context_iteration(nullptr, true);
    }
    // Those of one priority run in the order they were posted
    bool idlesRan = false;
    const guint last = g_idle_add(
            +[](gpointer ran) -> gboolean {
                *static_cast<bool*>(ran) = true;
                return G_SOURCE_REMOVE;
            },
            &idlesRan);
    for (const gint64 limit = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
         !idlesRan && g_get_monotonic_time() < limit;) {
        g_main_context_iteration(nullptr, true);
    }
    if (!idlesRan) {
        g_source_remove(last);
    }
}

}  // namespace xoj::test
