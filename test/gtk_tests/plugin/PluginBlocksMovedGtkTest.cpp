/*
 * Xournal++
 *
 * Blocks of a panel which move, or get another widget, while the user is at them
 *
 * @license GNU GPLv2 or later
 */

#include <string>

#include <gtest/gtest.h>

#include "../gui/SidebarGtkFixture.h"  // for PoisonFreedMemory
#include "control/Control.h"

#include "BlocksDriver.h"
#include "RealInput.h"

#ifdef ENABLE_PLUGINS

using xoj::test::runMainLoop;

namespace {

/// The buttons x, y and z, and a command for each way in which x can lose its place
constexpr const char* MOVES = R"LUA(
local function b(id) return { kind = 'button', id = id, label = id, run = function() report(id) end } end
local first = { b('x'), b('y'), { kind = 'column', id = 'c', b('z') } }
set(first)
cmd('reset', function() set(first) end)
cmd('parent', function() set{ b('y'), { kind = 'column', id = 'c', b('z'), b('x') } } end)
cmd('order', function() set{ b('y'), b('x'), { kind = 'column', id = 'c', b('z') } } end)
cmd('gone', function() set{ b('y'), { kind = 'column', id = 'c', b('z') } } end)
cmd('nudge', function() set{ { kind = 'label', id = 't', text = 'New' }, b('x'), b('y'), { kind = 'column', id = 'c', b('z') } } end)
)LUA";

/// A column which can grow, with a button and a long list in it. The list can also go into another column
constexpr const char* GROWS = R"LUA(
local rows = {}
for i = 1, 500 do rows[i] = { id = i, label = 'Row ' .. i } end
local function show(grow, elsewhere)
    local l = { kind = 'list', id = 'l', rows = rows, run = function(row) report('row ' .. row.id) end }
    local inside = { kind = 'button', id = 'b', label = 'Inside', run = function() report('b') end }
    set{ { kind = 'button', id = 'out', label = 'Outside', run = print },
         { kind = 'column', id = 'c', grow = grow, inside, not elsewhere and l or nil },
         elsewhere and { kind = 'column', id = 'd', l } or nil }
end
show(false)
cmd('grow', function() show(true) end)
cmd('shrink', function() show(false) end)
cmd('elsewhere', function() show(false, true) end)
cmd('select', function() p:select(300) end)
)LUA";

class PluginBlocksMoved: public PluginBlocks {
protected:
    double placeOfList() const {
        return gtk_adjustment_get_value(gtk_scrolled_window_get_vadjustment(
                GTK_SCROLLED_WINDOW(gtk_widget_get_ancestor(list(), GTK_TYPE_SCROLLED_WINDOW))));
    }
    bool looksPressed() const {
        return findWidget(GTK_WIDGET(gtkWindow()), [](GtkWidget* w) {
                   return GTK_IS_BUTTON(w) && ((gtk_widget_get_state_flags(w) & GTK_STATE_FLAG_ACTIVE) != 0 ||
                                               gtk_widget_has_css_class(w, "keyboard-activating"));
               }) != nullptr;
    }
    /// The marked row, the keyboard and the place of scrolling go with the list
    void expectTheListKeepsAll(bool keyboardInList) {
        startWith(withBlocks(GROWS));
        run("select");
        runMainLoop(200);
        if (keyboardInList) {
            focus("Row 300");
        } else {
            gtk_widget_grab_focus(button("Outside"));
        }
        const double before = placeOfList();
        ASSERT_GT(before, 1000);
        for (const char* how: {"grow", "shrink", "elsewhere", "shrink"}) {
            SCOPED_TRACE(how);
            run(how);
            runMainLoop(300);
            ASSERT_TRUE(list()) << "what was in the column is gone";
            EXPECT_NEAR(placeOfList(), before, 40);
            EXPECT_EQ(marked(), "Row 300");
            EXPECT_EQ(focusedKey(), keyboardInList ? "list l" : "button out");
            EXPECT_EQ(withKeyboard(), keyboardInList ? "Row 300" : "");
        }
    }
};

}  // namespace

TEST_F(PluginBlocksMoved, aColumnGrowsWithTheKeyboardOnItsButton) {
    startWith(withBlocks(GROWS));
    letButtonsAge();
    gtk_widget_grab_focus(button("Inside"));
    for (const char* how: {"grow", "shrink"}) {
        SCOPED_TRACE(how);
        run(how);
        runMainLoop(300);  // GTK may take the keyboard away later
        ASSERT_TRUE(button("Inside")) << "what was in the column is gone";
        EXPECT_TRUE(list());
        EXPECT_EQ(focusedKey(), "button b");
    }
    key(GDK_KEY_Return);
    runMainLoop(300);
    EXPECT_EQ(output(), Lines{"b"});
}

TEST_F(PluginBlocksMoved, aListKeepsItsPlaceAndMark) { expectTheListKeepsAll(false); }
TEST_F(PluginBlocksMoved, aListKeepsItsPlaceMarkAndTheKeyboard) { expectTheListKeepsAll(true); }

/// Two contents before GTK draws
TEST_F(PluginBlocksMoved, aColumnGrowsAndShrinksInOneFrame) {
    startWith(withBlocks(GROWS));
    gtk_widget_grab_focus(button("Inside"));
    bool grows = true;
    for (const char* how: {"grow", "shrink", "grow", "shrink"}) {
        ASSERT_TRUE(control->getCommands().run(std::string("calltest.") + how));
        // Not a step further than until the view has shown it
        for (int i = 0; i < 50 && static_cast<bool>(GTK_IS_SCROLLED_WINDOW(block("column c"))) != grows; ++i) {
            g_main_context_iteration(nullptr, false);
        }
        ASSERT_EQ(static_cast<bool>(GTK_IS_SCROLLED_WINDOW(block("column c"))), grows) << how;
        EXPECT_TRUE(button("Inside")) << how;
        grows = !grows;
    }
    runMainLoop(300);
    EXPECT_EQ(focusedKey(), "button b");
}

/// Else the next key would press the first button
TEST_F(PluginBlocksMoved, aMarkedLabelKeepsTheKeyboardAndItsMark) {
    startWith(withBlocks(R"LUA(
local b = { kind = 'button', id = 'del', label = 'Delete', run = function() report('deleted') end }
local t = { kind = 'label', id = 't', text = 'Some text to read' }
set{ b, t }
cmd('move', function() set{ b, { kind = 'column', id = 'c', t } } end)
cmd('grow', function() set{ b, { kind = 'column', id = 'c', grow = true, t } } end)
)LUA"));
    GtkWidget* t = text("Some text to read");
    ASSERT_TRUE(t);
    gtk_widget_set_focusable(t, true);  // As a click does
    gtk_widget_grab_focus(t);
    gtk_label_select_region(GTK_LABEL(t), 5, 9);
    settle();
    for (const char* how: {"move", "grow"}) {
        SCOPED_TRACE(how);
        run(how);
        runMainLoop(300);
        EXPECT_EQ(focusedKey(), "label t");
        int from = 0, to = 0;
        EXPECT_TRUE(gtk_label_get_selection_bounds(GTK_LABEL(t), &from, &to));
        EXPECT_EQ(from, 5);
        EXPECT_EQ(to, 9);
    }
}

TEST_F(PluginBlocksMoved, theKeyboardOfThePageIsNotTaken) {
    startWith(withBlocks(MOVES));
    gtk_widget_grab_focus(xournal->getWidget());
    for (const char* how: {"parent", "order", "gone", "nudge", "reset"}) {
        run(how);
        runMainLoop(200);
        EXPECT_EQ(gtk_window_get_focus(gtkWindow()), xournal->getWidget()) << how;
    }
}

TEST_F(PluginBlocksMoved, aRowTakesThePanelAwayAfterSettingItTwice) {
    const xoj::sidebar_test::PoisonFreedMemory poison;
    startWith(withBlocks(R"LUA(
set{ { kind = 'column', id = 'c', { kind = 'list', id = 'l', rows = { { id = 1, label = 'One' } }, run = function()
    set{ { kind = 'column', id = 'c', grow = true, { kind = 'label', text = 'x' } } } set{} p:remove() report('removed') end } } }
)LUA"));
    focus("One");
    key(GDK_KEY_Return);
    runMainLoop(300);
    EXPECT_EQ(output(), Lines{"removed"});
    EXPECT_FALSE(content());
}

/// The app speaks of the row, whatever its id is
TEST_F(PluginBlocksMoved, errorsWithAWrongIdOfARow) {
    startWith(withBlocks(R"LUA(
try{ { kind = 'list', id = 'l', rows = { { id = 'a\0b' } } } }
try{ { kind = 'list', id = 'l', rows = { { id = ('r'):rep(5000) } } } }
set{ { kind = 'list', id = 'l' } }
for _, id in ipairs{ 'a\0b', ('r'):rep(5000) } do local _, m = pcall(p.select, p, id) report(m) end
)LUA"));
    const Lines said = output();
    ASSERT_EQ(said.size(), 4U);
    for (size_t i = 0; i < said.size(); ++i) {
        EXPECT_LT(said[i].size(), 300U);
        EXPECT_NE(said[i].find(i < 2 ? "needs a \"label\"" : "there is no row with the id \""), std::string::npos)
                << said[i].substr(0, 300);
        EXPECT_NE(said[i].find(i % 2 == 0 ? "b" : "…"), std::string::npos);
        EXPECT_TRUE(i < 2 || said[i].ends_with("\"")) << said[i].substr(0, 300);
    }
}

#ifndef _WIN32

/// The click is lost, and nothing else is pressed
TEST_F(PluginBlocksMoved, realClickOnAButtonWhichMoves) {
    startWith(withBlocks(MOVES));
    xoj::test::RealInput input;
    if (!input.open(gtkWindow())) {
        GTEST_SKIP() << "no X server with XTEST";
    }
    for (const char* how: {"parent", "order", "gone", "nudge"}) {
        SCOPED_TRACE(how);
        run("reset");
        letButtonsAge();
        const size_t before = output().size();
        input.moveTo(button("x"));
        input.button(true);
        EXPECT_TRUE(looksPressed()) << "the event has arrived";
        run(how);
        runMainLoop(400);
        input.button(false);
        runMainLoop(200);
        EXPECT_FALSE(looksPressed());
        EXPECT_EQ(output().size(), before) << "something was pressed";
        input.moveTo(button("y"));
        input.button(true);
        input.button(false);
        ASSERT_EQ(output().size(), before + 1) << "the next click works";
        EXPECT_EQ(output().back(), "y");
    }
}

/// Real keys still arrive where the test says that the keyboard is
TEST_F(PluginBlocksMoved, realKeysAfterAMove) {
    startWith(withBlocks(GROWS));
    xoj::test::RealInput input;
    if (!input.open(gtkWindow())) {
        GTEST_SKIP() << "no X server with XTEST";
    }
    run("select");
    runMainLoop(200);
    focus("Row 300");
    size_t count = 0;
    for (const char* how: {"grow", "elsewhere", "shrink"}) {
        SCOPED_TRACE(how);
        run(how);
        runMainLoop(300);
        input.tap(xoj::test::RealInput::RETURN);
        ASSERT_EQ(output().size(), ++count);
        EXPECT_EQ(output().back(), "row 300");
    }
}

#endif

#endif
