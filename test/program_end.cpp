/*
 * Xournal++
 *
 * The threads which the tests left end before the static objects are destroyed, as in the program
 *
 * @license GNU GPLv2 or later
 */

#include <gtest/gtest.h>

#include "control/XournalMain.h"

namespace {
class WaitForThreads final: public testing::Environment {
    void TearDown() override { XournalMain::waitForThreads(); }
};

// gtest takes ownership
[[maybe_unused]] const auto* const waitsForThreads = testing::AddGlobalTestEnvironment(new WaitForThreads);
}  // namespace
