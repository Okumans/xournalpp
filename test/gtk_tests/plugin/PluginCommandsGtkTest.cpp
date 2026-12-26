/*
 * Xournal++
 *
 * Where the commands of plugins appear: menu, accelerators, keys of the canvas, toolbar
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <fstream>
#include <sstream>
#include <string>

#include <gtest/gtest.h>

#include "control/tools/TextEditor.h"
#include "gui/toolbarMenubar/model/ToolbarData.h"
#include "gui/toolbarMenubar/model/ToolbarEntry.h"
#include "gui/toolbarMenubar/model/ToolbarItem.h"

#include "InstalledPluginFixture.h"

#ifdef ENABLE_PLUGINS

namespace {

class PluginCommandsTest: public InstalledPluginTest {
protected:
    /// The labels of the menu, indented by their depth. A section is a line of its own.
    static void describe(GMenuModel* model, const std::string& indent, Lines& out) {
        for (int i = 0; i < g_menu_model_get_n_items(model); ++i) {
            char* label = nullptr;
            g_menu_model_get_item_attribute(model, i, G_MENU_ATTRIBUTE_LABEL, "s", &label);
            const std::string text = label ? label : "";
            g_free(label);
            if (auto* section = g_menu_model_get_item_link(model, i, G_MENU_LINK_SECTION)) {
                out.push_back(indent + "--");
                describe(section, indent, out);
                g_object_unref(section);
            } else if (auto* submenu = g_menu_model_get_item_link(model, i, G_MENU_LINK_SUBMENU)) {
                out.push_back(indent + text + " >");
                describe(submenu, indent + "  ", out);
                g_object_unref(submenu);
            } else {
                out.push_back(indent + text);
            }
        }
    }
    /// The menu "Plugin", without the plugins which come with the program (none is on by default)
    Lines pluginMenu() const {
        GMenuModel* bar = window->getMenuModel();
        Lines out;
        for (int i = 0; i < g_menu_model_get_n_items(bar); ++i) {
            char* label = nullptr;
            g_menu_model_get_item_attribute(bar, i, G_MENU_ATTRIBUTE_LABEL, "s", &label);
            if (label && std::string(label) == "Plugin") {
                auto* submenu = g_menu_model_get_item_link(bar, i, G_MENU_LINK_SUBMENU);
                describe(submenu, "", out);
                g_object_unref(submenu);
            }
            g_free(label);
        }
        return out;
    }

    /// The labels in the menu of the actions with this accelerator, in the order in which GTK has them
    Lines labelsFor(const char* accelerator) const {
        const auto commands = xoj::menu::collectMenuCommands(window->getMenuModel());
        Lines labels;
        for (const std::string& action: actionsFor(accelerator)) {
            const auto it = std::find_if(commands.begin(), commands.end(),
                                         [&](const auto& c) { return c.detailedAction == action; });
            labels.push_back(it == commands.end() ? action : it->label);
        }
        return labels;
    }

    static size_t countChildren(GtkWidget* box) {
        size_t n = 0;
        for (GtkWidget* w = gtk_widget_get_first_child(box); w; w = gtk_widget_get_next_sibling(w)) {
            ++n;
        }
        return n;
    }

    GtkWidget* buttonWithTooltip(const std::string& text) const {
        for (GtkWidget* w = gtk_widget_get_first_child(toolStrip()); w; w = gtk_widget_get_next_sibling(w)) {
            const char* tooltip = gtk_widget_get_tooltip_text(w);
            if (tooltip && text == tooltip) {
                return w;
            }
        }
        return nullptr;
    }
};

TEST_F(PluginCommandsTest, theMenuFollowsTheParentPaths) {
    addPlugin("second_plugin", "function initUi() app.registerUi{ menu = 'Only', callback = 'x' } end");
    addPlugin("first", R"LUA(
function initUi()
    app.registerUi{ menu = 'Root', callback = 'x' }
    app.registerUi{ menu = 'Deep', callback = 'x', parentPath = 'File/New' }
    app.registerUi{ menu = 'File', callback = 'x' }
    app.registerUi{ menu = 'Shallow', callback = 'x', parentPath = 'File' }
    app.registerUi{ menu = 'Slashes', callback = 'x', parentPath = '//File///New/' }
    app.registerUi{ callback = 'x', shortcut = 'k' }
    app.registerUi{ menu = 'With _mnemonic', callback = 'x' }
end)LUA");
    addPlugin("without", "function initUi() end");
    start();
    EXPECT_EQ(pluginMenu(), (Lines{
                                    "--",
                                    "Plugin Manager",
                                    "first >",
                                    "  Root",
                                    "  File >",
                                    "    New >",
                                    "      Deep",
                                    "      Slashes",
                                    "    Shallow",
                                    "  File",
                                    "  ",
                                    "  With _mnemonic",
                                    "second__plugin >",
                                    "  Only",
                            }));
}

TEST_F(PluginCommandsTest, registerUiCountsTheEntriesOfThePlugin) {
    const char* script = R"LUA(
function initUi()
    for i = 1, 3 do
        local keys = 0
        local ref = app.registerUi{ menu = 'Entry ' .. i, callback = 'x', toolbarId = i == 2 and 'button' or nil }
        for _ in pairs(ref) do keys = keys + 1 end
        report(ref.menuId .. ' ' .. keys)
    end
end)LUA";
    addPlugin("one", script);
    addPlugin("two", script);
    start();
    EXPECT_EQ(output(), (Lines{"0 1", "1 1", "2 1", "0 1", "1 1", "2 1"}));
}

TEST_F(PluginCommandsTest, theModeIsGivenToTheCallback) {
    install(R"LUA(
function initUi()
    app.registerUi{ menu = 'A', callback = 'show', mode = 7, accelerator = '<Control><Alt>F9', shortcut = 'j',
                    toolbarId = 'calltest' }
    app.registerUi{ menu = 'B', callback = 'show', shortcut = 'k' }
end
function show(...) report(select('#', ...) .. ' ' .. tostring((...))) end
)LUA");
    activateMenuEntry();
    pressKey(GDK_KEY_j);
    clickToolButton();
    pressKey(GDK_KEY_k);
    EXPECT_EQ(output(), (Lines{"1 7", "1 7", "1 7", "0 nil"}));
}

/// GTK decides by this order which of two commands with the same accelerator runs
TEST_F(PluginCommandsTest, theOrderOfTheAccelerators) {
    addPlugin("b", R"LUA(
function initUi()
    app.registerUi{ menu = 'b1', callback = 'x', accelerator = '<Control><Alt>F9' }
end)LUA");
    addPlugin("a", R"LUA(
function initUi()
    app.registerUi{ menu = 'a1', callback = 'x', accelerator = '<Control><Alt>F9' }
    app.registerUi{ menu = 'a undo', callback = 'x', accelerator = '<Control>z' }
    app.registerUi{ menu = 'a new', callback = 'x', accelerator = '<Control>n' }
    app.registerUi{ menu = 'a2', callback = 'x', accelerator = '<Alt><Primary>F9' }
    app.registerUi{ menu = 'none', callback = 'x' }
    app.registerUi{ menu = 'not a key', callback = 'x', accelerator = 'nonsense' }
end)LUA");
    start();
    EXPECT_EQ(labelsFor("<Control><Alt>F9"), (Lines{"a1", "a2", "b1"}));
    // A plugin comes after the actions which are set up with their accelerators, and before those of the menu file
    EXPECT_EQ(labelsFor("<Control>z"), (Lines{"Undo", "a undo"}));
    EXPECT_EQ(labelsFor("<Control>n"), (Lines{"a new", "New"}));
}

TEST_F(PluginCommandsTest, theFirstCommandWithAKeyOfTheCanvasRuns) {
    addPlugin("b", R"LUA(
function initUi() app.registerUi{ menu = 'b', callback = 'run', shortcut = 'j' } end
function run() report('b') end)LUA");
    addPlugin("a", R"LUA(
function initUi()
    app.registerUi{ menu = 'a1', callback = 'run', mode = 1, shortcut = 'j' }
    app.registerUi{ menu = 'a2', callback = 'run', mode = 2, shortcut = 'j' }
    app.registerUi{ menu = 'a3', callback = 'run', mode = 3, shortcut = '<Shift>j' }
    app.registerUi{ menu = 'a4', callback = 'fails', shortcut = 'k' }
end
function run(mode) report('a' .. mode) end
function fails() error('broken') end)LUA");
    start();
    EXPECT_TRUE(pressKey(GDK_KEY_j));
    EXPECT_TRUE(pressKey(GDK_KEY_J, GDK_SHIFT_MASK));
    EXPECT_TRUE(pressKey(GDK_KEY_J)) << "with Caps Lock";
    EXPECT_TRUE(pressKey(GDK_KEY_k)) << "an error does not give the key to something else";
    EXPECT_EQ(output(), (Lines{"a1", "a3", "a1"}));
    destroyMessageDialogs();

    control->block("job");
    EXPECT_TRUE(pressKey(GDK_KEY_j)) << "nor does a running job";
    control->unblock("job");
    EXPECT_EQ(output().size(), 3u);
}

TEST_F(PluginCommandsTest, aKeyOfTheCanvasIsALetterWhileTextIsWritten) {
    install(R"LUA(
function initUi() app.registerUi{ menu = 'a', callback = 'run', shortcut = 'j' } end
function run() report('ran') end)LUA");
    choose(TOOL_TEXT);
    view->startText(100, 300);
    ASSERT_NE(control->getTextEditor(), nullptr);
    pressKey(GDK_KEY_j);
    EXPECT_EQ(output(), Lines{});
}

constexpr const char* TWO_BUTTONS = R"LUA(
function initUi()
    app.registerUi{ menu = 'First button', callback = 'run', mode = 1, toolbarId = 'calltest', iconName = 'edit-copy' }
    app.registerUi{ menu = 'Second button', callback = 'run', mode = 2, toolbarId = 'other' }
end
function run(mode) report('button ' .. mode) end
)LUA";

TEST_F(PluginCommandsTest, aLayoutPlacesTheButtonOfAPlugin) {
    writeToolbarIni("[places]\nname=Places\ntoolbarTop1=Plugin::calltest,PEN\ntoolbarVersion=2\n");
    install(TWO_BUTTONS);
    window->toolbarSelected("places");
    pump();
    GtkWidget* button = gtk_widget_get_first_child(toolStrip());
    ASSERT_TRUE(button);
    EXPECT_STREQ(gtk_widget_get_tooltip_text(button), "First button");
    EXPECT_TRUE(gtk_widget_get_sensitive(button));
    g_signal_emit_by_name(button, "clicked");
    pump();
    EXPECT_EQ(output(), Lines{"button 1"});
}

/// The program never writes toolbar.ini, so the place of a plugin which is off or removed stays
TEST_F(PluginCommandsTest, anUnknownPluginInALayoutIsKept) {
    const std::string text = "[places]\nname=Places\ntoolbarTop1=Plugin::x,PEN\ntoolbarVersion=2\n";
    const fs::path file = writeToolbarIni(text);
    install("function initUi() end");
    window->toolbarSelected("places");
    pump();
    EXPECT_EQ(countChildren(toolStrip()), 1u) << "only the pen";
    ASSERT_NE(window->getSelectedToolbar(), nullptr);
    ASSERT_EQ(window->getSelectedToolbar()->getContents().size(), 1u);
    EXPECT_EQ(window->getSelectedToolbar()->getContents()[0].getItems()[0].getName(), "Plugin::x");
    control->getSettings()->save();
    std::ostringstream now;
    now << std::ifstream(file).rdbuf();
    EXPECT_EQ(now.str(), text);
}

}  // namespace

#endif
