/*
 * Xournal++
 *
 * Blocks of a panel: a held key runs one thing, whatever comes under the keyboard meanwhile
 *
 * @license GNU GPLv2 or later
 */

#include <string>

#include <gtest/gtest.h>

#include "control/Control.h"

#include "BlocksDriver.h"
#include "RealInput.h"

#ifdef ENABLE_PLUGINS

using xoj::test::runMainLoop;

namespace {

/// `folder(n)` shows a list with an id of its own, whose row opens the next one
constexpr const char* FOLDERS = R"LUA(
function folder(n)
    set{ { kind = 'list', id = 'folder' .. n, rows = { { id = 1, label = 'In ' .. n } },
           run = function() report('folder ' .. n) folder(n + 1) end } }
end
folder(1)
)LUA";
/// A button whose list takes the keyboard
constexpr const char* OPEN = R"LUA(
set{ { kind = 'button', id = 'b', label = 'Open', run = function() report('open')
    set{ { kind = 'list', id = 'l', rows = { { id = 1, label = 'One' }, { id = 2, label = 'Two' } },
           run = function(row) report('row ' .. row.id) end } } end } }
)LUA";
/// One list, with another row after each run
constexpr const char* NEXT = R"LUA(
function show(n) set{ { kind = 'list', id = 'l', rows = { { id = n, label = 'Row ' .. n } },
    run = function(row) report(tostring(row.id)) show(n + 1) end } } end
show(1)
cmd('away', function() p:remove() end)
)LUA";

}  // namespace

TEST_F(PluginBlocks, aKeyHeldFromAButtonRunsNoRow) {
    startWith(withBlocks(OPEN));
    letButtonsAge();
    gtk_widget_grab_focus(button("Open"));
    keyDown(GDK_KEY_Return);
    runMainLoop(300);
    ASSERT_EQ(focusedKey(), "list l");
    keyDown(GDK_KEY_Return);
    EXPECT_EQ(output(), Lines{"open"});
    keyUp(GDK_KEY_Return);
    key(GDK_KEY_Return);
    EXPECT_EQ(output(), (Lines{"open", "row 1"}));
}

TEST_F(PluginBlocks, aKeyHeldFromAListRunsNoRowOfAnother) {
    startWith(withBlocks(FOLDERS));
    focus("In 1");
    for (int i = 0; i < 3; ++i) {
        keyDown(GDK_KEY_Return);
    }
    EXPECT_EQ(output(), Lines{"folder 1"});
}

/// A desktop may let a key wait for 2 s before it repeats itself
TEST_F(PluginBlocks, aSlowRepeatIsStillOne) {
    startWith(withBlocks(NEXT));
    focus("Row 1");
    keyDown(GDK_KEY_Return);
    runMainLoop(1100);
    keyDown(GDK_KEY_Return);
    EXPECT_EQ(output(), Lines{"1"});
}

/// The key goes up while the keyboard is on the page
TEST_F(PluginBlocks, aReleaseOutsideOfThePanelCounts) {
    startWith(withBlocks(NEXT));
    focus("Row 1");
    keyDown(GDK_KEY_Return);
    gtk_widget_grab_focus(xournal->getWidget());
    keyUp(GDK_KEY_Return);
    focus("Row 2");
    keyDown(GDK_KEY_Return);
    EXPECT_EQ(output(), (Lines{"1", "2"}));
}

/// The same while no widget has the keyboard
TEST_F(PluginBlocks, aReleaseWithoutAFocusCounts) {
    startWith(withBlocks(FOLDERS));
    focus("In 1");
    keyDown(GDK_KEY_Return);
    gtk_window_set_focus(gtkWindow(), nullptr);
    keyUp(GDK_KEY_Return);
    focus("In 2");
    keyDown(GDK_KEY_Return);
    EXPECT_EQ(output(), (Lines{"folder 1", "folder 2"}));
}

TEST_F(PluginBlocks, aReleaseAfterThePanelWasClosedCounts) {
    startWith(withBlocks(NEXT));
    focus("Row 1");
    keyDown(GDK_KEY_Return);
    control->setShowSidebar(false);
    settle();
    keyUp(GDK_KEY_Return);
    control->setShowSidebar(true);
    settle();
    focus("Row 2");
    keyDown(GDK_KEY_Return);
    EXPECT_EQ(output(), (Lines{"1", "2"}));
}

#ifndef _WIN32

#define NEEDS_REAL_INPUT(input)                      \
    xoj::test::RealInput input;                      \
    if (!input.open(gtkWindow())) {                  \
        GTEST_SKIP() << "no X server with XTEST";    \
    }

using xoj::test::RealInput;

TEST_F(PluginBlocks, realKeyHeldFromAButtonIntoAList) {
    startWith(withBlocks(OPEN));
    NEEDS_REAL_INPUT(input);
    letButtonsAge();
    gtk_widget_grab_focus(button("Open"));
    input.hold(RealInput::RETURN, 1500);
    EXPECT_EQ(output(), Lines{"open"});
    input.tap(RealInput::RETURN);
    EXPECT_EQ(output(), (Lines{"open", "row 1"}));
}

TEST_F(PluginBlocks, realKeyHeldFromAListIntoAnother) {
    startWith(withBlocks(FOLDERS));
    NEEDS_REAL_INPUT(input);
    focus("In 1");
    input.hold(RealInput::RETURN, 1500);
    EXPECT_EQ(output(), Lines{"folder 1"});
    input.tap(RealInput::RETURN);
    EXPECT_EQ(output(), (Lines{"folder 1", "folder 2"}));
}

TEST_F(PluginBlocks, realKeyHeldInOneList) {
    startWith(withBlocks(NEXT));
    NEEDS_REAL_INPUT(input);
    focus("Row 1");
    input.hold(RealInput::RETURN, 1500);
    EXPECT_EQ(output(), Lines{"1"});
    input.tap(RealInput::RETURN);
    input.tap(RealInput::RETURN);
    EXPECT_EQ(output(), (Lines{"1", "2", "3"}));
}

/// The other window gets the release. Right after it is closed the key works
TEST_F(PluginBlocks, realReleaseGoesToAnotherWindow) {
    startWith(withBlocks("set{ { kind = 'list', id = 'l', rows = { { id = 1, label = 'One' } },\n"
                         "       run = function() report('run') end } }"));
    NEEDS_REAL_INPUT(input);
    focus("One");
    input.key(RealInput::RETURN, true);
    ASSERT_EQ(output(), Lines{"run"});
    GtkWidget* other = gtk_window_new();
    gtk_window_present(GTK_WINDOW(other));
    runMainLoop(200);
    input.giveKeyboardTo(GTK_WINDOW(other));
    input.key(RealInput::RETURN, false);
    gtk_window_destroy(GTK_WINDOW(other));
    input.giveKeyboardTo(gtkWindow());
    input.key(RealInput::RETURN, true);
    input.key(RealInput::RETURN, false);
    EXPECT_EQ(output(), (Lines{"run", "run"}));
}

/// The panel goes while the key is down
TEST_F(PluginBlocks, realKeyHeldWhileThePanelIsRemoved) {
    startWith(withBlocks(NEXT));
    NEEDS_REAL_INPUT(input);
    focus("Row 1");
    input.key(RealInput::RETURN, true);
    run("away");
    EXPECT_FALSE(content());
    runMainLoop(700);
    input.key(RealInput::RETURN, false);
    EXPECT_EQ(output(), Lines{"1"});
}

#endif

#endif
