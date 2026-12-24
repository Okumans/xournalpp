/*
 * Xournal++
 *
 * A task which waits while something is busy, but not for ever
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>

#include <glib.h>
#include <gtest/gtest.h>

#include "control/PostponedWhileBusy.h"

using namespace std::chrono_literals;

namespace {

/// Runs the main loop until `done`, for some seconds at most
template <class Done>
void runUntil(Done done) {
    const gint64 end = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
    const guint wakeUp = g_timeout_add(1, +[](gpointer) -> gboolean { return G_SOURCE_CONTINUE; }, nullptr);
    while (!done() && g_get_monotonic_time() < end) {
        g_main_context_iteration(nullptr, true);
    }
    g_source_remove(wakeUp);
}

TEST(PostponedWhileBusy, runsAtOnceWhenNothingIsBusy) {
    int runs = 0;
    PostponedWhileBusy task([] { return false; }, [&] { ++runs; });
    task.request();
    EXPECT_EQ(runs, 1);
}

TEST(PostponedWhileBusy, runsOnceWhenItIsOver) {
    bool busy = true;
    int runs = 0;
    int asked = 0;
    PostponedWhileBusy task([&] { return ++asked, busy; }, [&] { ++runs; }, 1h, 1ms);
    task.request();
    task.request();
    runUntil([&] { return asked >= 3; });
    EXPECT_EQ(runs, 0);

    busy = false;
    runUntil([&] { return runs > 0; });
    const int afterwards = asked;
    g_usleep(5000);
    while (g_main_context_iteration(nullptr, false)) {}
    EXPECT_EQ(runs, 1);
    EXPECT_EQ(asked, afterwards);
}

TEST(PostponedWhileBusy, runsAfterTheLongestDelayThoughStillBusy) {
    int runs = 0;
    PostponedWhileBusy task([] { return true; }, [&] { ++runs; }, 30ms, 1ms);
    const gint64 start = g_get_monotonic_time();
    task.request();
    EXPECT_EQ(runs, 0);
    runUntil([&] { return runs > 0; });
    EXPECT_EQ(runs, 1);
    EXPECT_GE(g_get_monotonic_time() - start, 30 * 1000);
}

TEST(PostponedWhileBusy, aCancelledRequestNeverRuns) {
    int runs = 0;
    PostponedWhileBusy task([] { return true; }, [&] { ++runs; }, 10ms, 1ms);
    task.request();
    task.cancel();
    bool later = false;
    g_timeout_add(40, +[](gpointer p) -> gboolean { return *static_cast<bool*>(p) = true, G_SOURCE_REMOVE; }, &later);
    runUntil([&] { return later; });
    EXPECT_EQ(runs, 0);
}

}  // namespace
