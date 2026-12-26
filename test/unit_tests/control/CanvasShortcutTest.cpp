/*
 * Xournal++
 *
 * Tests for canvas-scoped shortcut parsing and matching.
 *
 * @license GNU GPLv2 or later
 */

#include <gdk/gdk.h>
#include <gtest/gtest.h>

#include "control/commands/CanvasShortcut.h"

TEST(CanvasShortcutTest, ParsesPlainKey) {
    const auto shortcut = xoj::commands::parseShortcut("t");

    ASSERT_TRUE(shortcut);
    EXPECT_EQ(shortcut->keyval, GDK_KEY_t);
    EXPECT_EQ(shortcut->modifiers, GdkModifierType(0));
    EXPECT_TRUE(xoj::commands::matchesShortcut(*shortcut, GDK_KEY_t, GdkModifierType(0)));
    EXPECT_FALSE(xoj::commands::matchesShortcut(*shortcut, GDK_KEY_t, GDK_SHIFT_MASK));
}

TEST(CanvasShortcutTest, ParsesNamedPunctuationKey) {
    const auto shortcut = xoj::commands::parseShortcut("slash");

    ASSERT_TRUE(shortcut);
    EXPECT_EQ(shortcut->keyval, GDK_KEY_slash);
    EXPECT_EQ(shortcut->modifiers, GdkModifierType(0));
    EXPECT_TRUE(xoj::commands::matchesShortcut(*shortcut, GDK_KEY_slash, GdkModifierType(0)));
}

TEST(CanvasShortcutTest, MatchesShiftedKeyCaseInsensitively) {
    const auto shortcut = xoj::commands::parseShortcut("<Shift>j");

    ASSERT_TRUE(shortcut);
    EXPECT_EQ(shortcut->keyval, GDK_KEY_j);
    EXPECT_EQ(shortcut->modifiers, GDK_SHIFT_MASK);
    EXPECT_TRUE(xoj::commands::matchesShortcut(*shortcut, GDK_KEY_j, GDK_SHIFT_MASK));
    EXPECT_TRUE(xoj::commands::matchesShortcut(*shortcut, GDK_KEY_J, GDK_SHIFT_MASK));
    EXPECT_TRUE(xoj::commands::matchesShortcut(*shortcut, GDK_KEY_J, GdkModifierType(0)));
    EXPECT_FALSE(xoj::commands::matchesShortcut(*shortcut, GDK_KEY_j, GdkModifierType(0)));
    EXPECT_FALSE(
            xoj::commands::matchesShortcut(*shortcut, GDK_KEY_j, GdkModifierType(GDK_CONTROL_MASK | GDK_SHIFT_MASK)));
}

TEST(CanvasShortcutTest, RejectsEmptyAndInvalidShortcuts) {
    EXPECT_FALSE(xoj::commands::parseShortcut(""));
    EXPECT_FALSE(xoj::commands::parseShortcut("<Shift>"));
}
