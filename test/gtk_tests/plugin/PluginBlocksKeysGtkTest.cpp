/*
 * Xournal++
 *
 * The keys of buttons beside fields: what is typed into a field, or chooses in a list, presses nothing
 *
 * @license GNU GPLv2 or later
 */

#include <string>

#include <gtest/gtest.h>

#include "BlocksDriver.h"
#include "RealInput.h"
#include "TestInputMethod.h"

#ifdef ENABLE_PLUGINS
namespace {

constexpr const char* BESIDE = R"LUA(
local function say(what) return function() report(what) end end
set{
    { kind = 'text', id = 'line', label = 'Line' },
    { kind = 'text', id = 'lines', label = 'Lines', lines = 3 },
    { kind = 'number', id = 'n', label = 'Number', min = 0, max = 1000, default = 3 },
    { kind = 'choice', id = 'c', label = 'Choice', choices = { 'cm', 'in' } },
    { kind = 'text', id = 'name', label = 'Name', check = function(t) if t == '' then return 'Say a name' end end },
    { kind = 'button', id = 'a', label = 'A', key = 'a', run = say('a') },
    { kind = 'button', id = 'one', label = 'One', key = '1', run = say('1') },
    { kind = 'button', id = 'space', label = 'Space', key = 'space', run = say('space') },
    { kind = 'button', id = 'go', label = 'Go', key = 'g', needsValid = true,
      run = function(values) report('go ' .. values.name) end },
    { kind = 'button', id = 'off', label = 'Off', key = 'o', needsValid = true, enabled = false, run = say('off') },
}
)LUA";

class BlocksKeysBesideFields: public PluginBlocks {
protected:
    void start() {
        startWith(withBlocks(BESIDE));
        letButtonsAge();
    }
    /// What has the keyboard in a field: a text, or the text of a number
    GtkWidget* editableOf(const std::string& key) const {
        GtkWidget* found = findWidget(block(key), [](GtkWidget* w) { return GTK_IS_TEXT(w) || GTK_IS_TEXT_VIEW(w); });
        EXPECT_TRUE(found) << key;
        return found;
    }
    void focusField(const std::string& key) {
        ASSERT_TRUE(gtk_widget_grab_focus(editableOf(key))) << key;
        settle();
    }
    std::string typed(const std::string& key) const {
        GtkWidget* w = editableOf(key);
        if (GTK_IS_TEXT(w)) {
            return gtk_editable_get_text(GTK_EDITABLE(w));
        }
        GtkTextBuffer* buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(w));
        GtkTextIter from, to;
        gtk_text_buffer_get_bounds(buffer, &from, &to);
        g_autofree char* text = gtk_text_buffer_get_text(buffer, &from, &to, true);
        return text;
    }
    bool hasKeyboard(const std::string& key) const {
        GtkWidget* focus = gtk_root_get_focus(GTK_ROOT(gtkWindow()));
        GtkWidget* of = block(key);
        return focus && of && (focus == of || gtk_widget_is_ancestor(focus, of));
    }
};

TEST_F(BlocksKeysBesideFields, noButtonIsPressedWhileAFieldHasTheKeyboard) {
    start();
    for (const char* field: {"text line", "text lines", "number n"}) {
        focusField(field);
        for (const guint sent: {GDK_KEY_a, GDK_KEY_1, GDK_KEY_space, GDK_KEY_g}) {
            key(sent);
        }
        key(GDK_KEY_1, GDK_SHIFT_MASK);
        EXPECT_EQ(output(), Lines{}) << field;
    }
    // The same keys do press on a button
    ASSERT_TRUE(gtk_widget_grab_focus(block("button a")));
    key(GDK_KEY_1);
    EXPECT_EQ(output(), Lines{"1"});
}

TEST_F(BlocksKeysBesideFields, aKeyAsksTheFieldsFirst) {
    start();
    ASSERT_TRUE(gtk_widget_grab_focus(block("button a")));
    key(GDK_KEY_g);
    EXPECT_EQ(output(), Lines{});
    EXPECT_TRUE(hasKeyboard("text name")) << "the refused field has the keyboard";
    gtk_editable_set_text(GTK_EDITABLE(editableOf("text name")), "Lima");
    settle();
    ASSERT_TRUE(gtk_widget_grab_focus(block("button a")));
    key(GDK_KEY_g);
    EXPECT_EQ(output(), Lines{"go Lima"});
}

TEST_F(BlocksKeysBesideFields, theKeyOfADisabledButtonAsksNoField) {
    start();
    ASSERT_TRUE(gtk_widget_grab_focus(block("button a")));
    key(GDK_KEY_o);
    EXPECT_EQ(output(), Lines{});
    EXPECT_TRUE(hasKeyboard("button a")) << "the keyboard stays";
}

#ifndef _WIN32

#define NEEDS_REAL_INPUT(input)                   \
    xoj::test::RealInput input;                   \
    if (!input.open(gtkWindow())) {               \
        GTEST_SKIP() << "no X server with XTEST"; \
    }

/// The numbers of X
constexpr unsigned long SPACE = 0x20;
constexpr unsigned long ESCAPE = 0xff1b;

// Without Shift and Ctrl: here the server takes them from no test
TEST_F(BlocksKeysBesideFields, realKeysTypedIntoAFieldPressNothing) {
    start();
    NEEDS_REAL_INPUT(input);
    for (const char* field: {"text line", "text lines"}) {
        focusField(field);
        input.tap('a');
        input.tap('g');
        input.tap('1');
        input.tap(SPACE);
        input.tap('o');
        EXPECT_EQ(typed(field), "ag1 o") << field;
    }
    focusField("number n");
    input.tap('1');
    input.tap(SPACE);
    EXPECT_NE(typed("number n"), "3") << "it was typed";
    EXPECT_EQ(output(), Lines{});
}

TEST_F(BlocksKeysBesideFields, realKeysInAnOpenListOfChoicesPressNothing) {
    start();
    NEEDS_REAL_INPUT(input);
    GtkWidget* dropDown = findWidget(block("choice c"), [](GtkWidget* w) { return GTK_IS_DROP_DOWN(w); });
    ASSERT_TRUE(dropDown);
    const auto isOpen = [&]() {
        return findWidget(dropDown, [](GtkWidget* w) { return GTK_IS_POPOVER(w) && gtk_widget_get_mapped(w); }) !=
               nullptr;
    };
    ASSERT_TRUE(gtk_widget_child_focus(dropDown, GTK_DIR_TAB_FORWARD));
    input.tap(SPACE);
    ASSERT_TRUE(isOpen()) << "Space opens the list, and is not the key of the button";
    input.tap('a');
    input.tap('1');
    input.tap('g');
    EXPECT_EQ(output(), Lines{});
    input.tap(ESCAPE);
    EXPECT_FALSE(isOpen());
    EXPECT_EQ(output(), Lines{});
}

TEST_F(BlocksKeysBesideFields, realKeysOfComposedTextPressNothing) {
    using namespace xoj::test::im;
    start();
    NEEDS_REAL_INPUT(input);
    testInputType();
    composing = false;
    imText.clear();
    g_object_set(editableOf("text line"), "im-module", "xoj-test", nullptr);
    focusField("text line");
    composing = true;
    input.tap('a');
    input.tap('g');
    EXPECT_EQ(imText, "ag") << "it is composed";
    EXPECT_EQ(output(), Lines{});
    input.tap(0xff0d);  // Enter takes it into the field
    composing = false;
    EXPECT_EQ(typed("text line"), "ag");
    EXPECT_EQ(output(), Lines{});
}
#endif

}  // namespace
#endif
