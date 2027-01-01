/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * What the program does at its start, and every GTK test needs as well
 *
 * @license GNU GPLv2 or later
 */

#include <gtest/gtest.h>

#include "util/GtkUtil.h"  // for keepClosedChoosersUntilReported

namespace {
/**
 * Without this, a window for a color or a font which is closed from outside the main loop (as a test does) is freed
 * before GTK destroys it a second time. Installed by whichever test happened to need it, a test which passes in the
 * whole suite crashed alone
 */
class AsTheProgramStarts final: public testing::Environment {
    void SetUp() override { xoj::util::gtk::keepClosedChoosersUntilReported(); }
};

// gtest takes ownership
[[maybe_unused]] const auto* const asTheProgramStarts = testing::AddGlobalTestEnvironment(new AsTheProgramStarts);
}  // namespace
