/*
 * Xournal++
 *
 * The helper of the tests which runs the main loop
 *
 * @license GNU GPLv2 or later
 */

#include <glib.h>
#include <gtest/gtest.h>

#include "WaitFor.h"

/// As on a slow machine, where the window redraws for longer than the test waits
TEST(WaitForTest, whatWasPostedRunsAlsoIfRedrawingTakesAllOfTheTime) {
    int redraws = 0;
    g_idle_add_full(
            G_PRIORITY_HIGH_IDLE + 20,
            +[](gpointer n) -> gboolean {
                g_usleep(20 * G_TIME_SPAN_MILLISECOND);
                return ++*static_cast<int*>(n) < 5 ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
            },
            &redraws, nullptr);
    bool ran = false;
    g_idle_add_once(+[](gpointer r) { *static_cast<bool*>(r) = true; }, &ran);

    xoj::test::runMainLoop(30);
    EXPECT_TRUE(ran);
    EXPECT_EQ(redraws, 5);
}
