/*
 * Xournal++
 *
 * Lua API, xoj.commands: the commands of a plugin, their buttons in the toolbar and what the plugin manager says
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <fstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "control/commands/CommandRegistry.h"
#include "gui/dialog/PluginDialog.h"
#include "gui/dialog/PluginDialogEntry.h"
#include "gui/menus/MenuIndex.h"
#include "plugin/Plugin.h"
#include "plugin/PluginController.h"
#include "util/StringUtils.h"

#include "InstalledPluginFixture.h"

#ifdef ENABLE_PLUGINS

namespace {

class LuaCommandsTest: public InstalledPluginTest {
protected:
    CommandRegistry& commands() const { return control->getCommands(); }

    bool runCommand(const std::string& id) {
        const bool ran = commands().run(id);
        pump();
        return ran;
    }

    /// The tooltips of the buttons of commands in the tool strip, in their order
    Lines commandButtons() const {
        Lines tooltips;
        for (GtkWidget* w: buttonWidgets()) {
            tooltips.emplace_back(gtk_widget_get_tooltip_text(w));
        }
        return tooltips;
    }
    std::vector<GtkWidget*> buttonWidgets() const {
        std::vector<GtkWidget*> widgets;
        for (GtkWidget* w = gtk_widget_get_first_child(toolStrip()); w; w = gtk_widget_get_next_sibling(w)) {
            const char* action = GTK_IS_ACTIONABLE(w) ? gtk_actionable_get_action_name(GTK_ACTIONABLE(w)) : nullptr;
            if (action && StringUtils::startsWith(action, "win.cmd.")) {
                widgets.push_back(w);
            }
        }
        return widgets;
    }
    int minimumWidth() const {
        int minimum = 0;
        gtk_widget_measure(GTK_WIDGET(gtkWindow()), GTK_ORIENTATION_HORIZONTAL, -1, &minimum, nullptr, nullptr,
                           nullptr);
        return minimum;
    }
};

TEST_F(LuaCommandsTest, aCommandHasMenuEntryButtonAndKeys) {
    install(R"LUA(
function initUi()
    command = xoj.commands.add{ id = 'say', label = 'Say_it', description = 'Says it', run = say, toolbar = true,
                                accelerator = '<Control><Alt>F9', canvasKey = 'j', menuPath = 'Deep/Er',
                                icon = 'edit-copy' }
    report(command.id)
end
function say(...) report('said ' .. select('#', ...)) end
)LUA");
    EXPECT_EQ(output(), Lines{"calltest.say"});
    activateMenuEntry();
    pressShortcut();
    ASSERT_EQ(commandButtons(), Lines{"Says it"});
    g_signal_emit_by_name(buttonWidgets().front(), "clicked");
    pump();
    EXPECT_TRUE(runCommand("calltest.say"));
    EXPECT_EQ(output(), (Lines{"calltest.say", "said 0", "said 0", "said 0", "said 0"}));

    const auto menu = xoj::menu::collectMenuCommands(window->getMenuModel());
    const auto it = std::find_if(menu.begin(), menu.end(), [&](const auto& c) { return c.action == menuAction(); });
    ASSERT_NE(it, menu.end());
    EXPECT_EQ(it->label, "Say_it") << "the label is a text: \"_\" is not a mnemonic";
    EXPECT_NE(it->path.find("Deep"), std::string::npos);
}

TEST_F(LuaCommandsTest, aSwitchGivesItsStateToTheFunction) {
    install(R"LUA(
function initUi()
    focus = xoj.commands.add{ id = 'on', label = 'On', checked = true, run = function(on) report(on) end }
    broken = xoj.commands.add{ id = 'broken', label = 'Broken', checked = false, run = function() error('no') end }
end
)LUA");
    EXPECT_TRUE(runCommand("calltest.on"));
    EXPECT_TRUE(runCommand("calltest.on"));
    EXPECT_EQ(output(), (Lines{"false", "true"}));

    EXPECT_TRUE(runCommand("calltest.broken"));
    EXPECT_EQ(commands().find("calltest.broken")->spec.checked, false) << "it did not do what the switch says";
    destroyMessageDialogs();
}

TEST_F(LuaCommandsTest, aCommandCanBeChangedAndRemoved) {
    install(R"LUA(
function initUi()
    command = xoj.commands.add{ id = 'x', label = 'First', toolbar = true, checked = false, run = change }
end
function change()
    command:setLabel('Second')
    command:setChecked(false)
    command:setEnabled(false)
    report(xoj.commands.run(command.id))
    command:setEnabled(true)
    again = xoj.commands.add{ id = 'y', label = 'Added later', toolbar = true, run = remove }
end
function remove()
    command:remove()
    again:remove()
    report(pcall(command.setLabel, command, 'Third'))
    report(select(2, pcall(command.setLabel, command, 'Third')))
end
)LUA");
    EXPECT_TRUE(runCommand("calltest.x"));
    EXPECT_EQ(commands().find("calltest.x")->spec.checked, false);
    EXPECT_EQ(commandButtons(), (Lines{"Second", "Added later"}));
    EXPECT_TRUE(runCommand("calltest.y"));
    EXPECT_EQ(commandButtons(), Lines{});
    EXPECT_TRUE(commands().getCommands().empty());
    const Lines lines = output();
    ASSERT_EQ(lines.size(), 3u);
    EXPECT_EQ(lines[0], "false") << "a disabled command does not run";
    EXPECT_EQ(lines[1], "false");
    EXPECT_NE(lines[2].find("The command \"calltest.x\" was removed"), std::string::npos) << lines[2];
}

TEST_F(LuaCommandsTest, wrongFieldsAreErrors) {
    install(R"LUA(
local function try(opts)
    local ok, message = pcall(xoj.commands.add, opts)
    report(ok and 'ok' or message)
end
function initUi()
    local run = function() end
    try{ label = 'a', run = run }
    try{ id = 'a b', label = 'a', run = run }
    try{ id = 'a', run = run }
    try{ id = 'a', label = 'a' }
    try{ id = 'a', label = 'a', run = 'name' }
    try{ id = 'a', label = 'a', run = run, checked = 'yes' }
    try{ id = 'a', label = 'a', run = run, accelerator = 'nonsense' }
    try{ id = 'a', label = 'a', run = run, canvasKey = 'nonsense' }
    try{ id = 'a', label = 'a', run = run, icon = 'missing.svg' }
    try{ id = 'a', label = 'a', run = run, menuPath = {} }
    try{ id = 'a', label = 'a', run = run, contextMenu = 'page' }
    try{ id = 'a', label = 'a', run = run, contextMenu = { 'pages', 'canvas' } }
    try{ id = 'a', label = 'a', run = run, contextMenu = { pages = true } }
    try{ id = 'a', label = 'a', run = run, contextMenu = true }
    try{ id = 'a', label = 'a', run = run }
    try{ id = 'a', label = 'a', run = run }
    try('text')
    local plain = xoj.commands.add{ id = 'b', label = 'b', run = run }
    report(select(2, pcall(plain.setChecked, plain, true)))
    report(select(2, pcall(plain.setLabel, plain, '')))
    report(select(2, pcall(plain.setLabel, 'text')))
end
)LUA");
    const Lines expected{"needs \"id\"",
                         "other characters",
                         "needs \"label\"",
                         "needs \"run\"",
                         "needs \"run\"",
                         "\"checked\" must be true or false",
                         "\"accelerator\" is not a key: \"nonsense\"",
                         "\"canvasKey\" is not a key: \"nonsense\"",
                         "no image \"missing.svg\"",
                         "\"menuPath\" must be a string",
                         "\"contextMenu\" must be one of these names or a list of them: \"pages\", \"layers\"",
                         "\"contextMenu\" must be one of these names",
                         "\"contextMenu\" must be one of these names",
                         "\"contextMenu\" must be one of these names",
                         "ok",
                         "a command with the id \"a\" already",
                         "table expected",
                         "is not a switch",
                         "must not be empty",
                         "table expected"};
    const Lines lines = output();
    ASSERT_EQ(lines.size(), expected.size());
    for (size_t i = 0; i < lines.size(); ++i) {
        EXPECT_NE(lines[i].find(expected[i]), std::string::npos) << i << ": " << lines[i];
    }
    EXPECT_EQ(commands().getCommands().size(), 2u);
}

TEST_F(LuaCommandsTest, iconsComeFromTheFolderOfThePlugin) {
    addPlugin("calltest", R"LUA(
function initUi()
    xoj.commands.add{ id = 'x', label = 'x', icon = 'icons/x-symbolic.svg', run = function() end }
    app.registerUi{ menu = 'old', callback = 'x', toolbarId = 'old', iconName = 'icons/x-symbolic.svg' }
    app.registerUi{ menu = 'name', callback = 'x', toolbarId = 'name', iconName = 'edit-copy' }
end)LUA");
    const fs::path icons = files.front() / "icons";
    fs::create_directories(icons);
    std::ofstream(icons / "x-symbolic.svg")
            << "<svg xmlns='http://www.w3.org/2000/svg' width='16' height='16'><path d='M2 2h12v12H2z'/></svg>";
    start();
    const auto all = commands().getCommands();
    ASSERT_EQ(all.size(), 3u);
    EXPECT_TRUE(fs::path(all[0]->spec.icon).is_absolute());
    EXPECT_TRUE(fs::equivalent(all[0]->spec.icon, icons / "x-symbolic.svg"));
    EXPECT_EQ(all[1]->spec.icon, all[0]->spec.icon);
    EXPECT_EQ(all[2]->spec.icon, "edit-copy");
}

constexpr const char* THREE_BUTTONS = R"LUA(
function initUi()
    app.registerUi{ menu = 'One', callback = 'x', toolbarId = 'one' }
    app.registerUi{ menu = 'Two', callback = 'x', toolbarId = 'two' }
    app.registerUi{ menu = 'No button', callback = 'x' }
    xoj.commands.add{ id = 'three', label = 'Three', toolbar = true, run = function() end }
    xoj.commands.add{ id = 'four', label = 'Four', run = function() end }
end)LUA";

TEST_F(LuaCommandsTest, buttonsWithoutAPlaceAreAtTheEndOfTheToolbar) {
    install(THREE_BUTTONS);
    EXPECT_EQ(commandButtons(), (Lines{"One", "Two", "Three"}));
    EXPECT_EQ(gtk_widget_get_last_child(toolStrip()), buttonWidgets().back());
    for (GtkWidget* w = gtk_widget_get_first_child(window->get("tbLeft1")); w; w = gtk_widget_get_next_sibling(w)) {
        const char* tooltip = gtk_widget_get_tooltip_text(w);
        EXPECT_STRNE(tooltip ? tooltip : "", "One");
    }
}

TEST_F(LuaCommandsTest, aPlaceInTheLayoutWins) {
    writeToolbarIni("[places]\nname=Places\ntoolbarTop1=Plugin::calltest.three,PEN\ntoolbarLeft1=Plugin::two,COLOR(0)"
                    "\ntoolbarVersion=2\n");
    install(THREE_BUTTONS);
    window->toolbarSelected("places");
    pump();
    EXPECT_EQ(commandButtons(), (Lines{"Three", "One"}));
    EXPECT_EQ(gtk_widget_get_first_child(toolStrip()), buttonWidgets().front());

    // Hiding is for the buttons which have no place
    control->getPluginController()->setButtonsHidden("calltest", true);
    pump();
    EXPECT_EQ(commandButtons(), Lines{"Three"});
}

TEST_F(LuaCommandsTest, theSettingHidesTheButtonsOfOnePlugin) {
    addPlugin("other", "function initUi() app.registerUi{ menu = 'Other', callback = 'x', toolbarId = 'o' } end");
    install(THREE_BUTTONS);
    EXPECT_EQ(commandButtons(), (Lines{"One", "Two", "Three", "Other"}));
    control->getPluginController()->setButtonsHidden("calltest", true);
    pump();
    EXPECT_EQ(commandButtons(), Lines{"Other"});
    control->getPluginController()->setButtonsHidden("calltest", false);
    pump();
    EXPECT_EQ(commandButtons(), (Lines{"One", "Two", "Three", "Other"}));
}

TEST_F(LuaCommandsTest, tenButtonsDoNotWidenTheWindow) {
    install("function initUi() for i = 1, 10 do app.registerUi{ menu = 'B' .. i, callback = 'x', toolbarId = 'b' .. i }"
            " end end");
    ASSERT_EQ(commandButtons().size(), 10u);
    const int with = minimumWidth();
    control->getPluginController()->setButtonsHidden("calltest", true);
    pump();
    ASSERT_EQ(commandButtons().size(), 0u);
    EXPECT_EQ(minimumWidth(), with);
}

/// The plugin of PLAN.md: a switch which hides sidebar and toolbars
TEST_F(LuaCommandsTest, focusMode) {
    install(R"LUA(
local before
function initUi()
    xoj.commands.add{ id = 'focus', label = 'Focus mode', checked = false, toolbar = true,
                      accelerator = '<Control><Alt>F9', run = focus }
end
function focus(on)
    if on then
        before = { app.getActionState('show-sidebar'), app.getActionState('show-toolbar') }
    end
    app.changeActionState('show-sidebar', not on and before[1])
    app.changeActionState('show-toolbar', not on and before[2])
end
)LUA");
    auto shown = [this](const char* action) {
        GVariant* state = g_action_group_get_action_state(G_ACTION_GROUP(gtkWindow()), action);
        const bool on = g_variant_get_boolean(state);
        g_variant_unref(state);
        return on;
    };
    const auto menu = xoj::menu::collectMenuCommands(window->getMenuModel());
    const auto entry = std::find_if(menu.begin(), menu.end(), [](const auto& c) { return c.label == "Focus mode"; });
    ASSERT_NE(entry, menu.end());
    const bool sidebar = shown("show-sidebar");
    ASSERT_TRUE(shown("show-toolbar"));
    ASSERT_EQ(buttonWidgets().size(), 1u);
    EXPECT_TRUE(GTK_IS_TOGGLE_BUTTON(buttonWidgets().front()));

    activateMenuEntry();
    EXPECT_FALSE(shown("show-sidebar"));
    EXPECT_FALSE(shown("show-toolbar"));
    EXPECT_TRUE(xoj::menu::isCommandChecked(gtkWindow(), *entry));

    activateMenuEntry();
    EXPECT_EQ(shown("show-sidebar"), sidebar);
    EXPECT_TRUE(shown("show-toolbar"));
    EXPECT_FALSE(xoj::menu::isCommandChecked(gtkWindow(), *entry));
    ASSERT_EQ(buttonWidgets().size(), 1u);
    EXPECT_FALSE(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(buttonWidgets().front())));
}

/// The error of a script at the start needs the window, which is not shown yet
TEST_F(LuaCommandsTest, anErrorAtTheStartIsShownWhenThereIsAWindow) {
    install("function initUi() app.registerUi{ menu = 'x' } end");
    ASSERT_EQ(messageDialogs().size(), 1u);
    EXPECT_EQ(gtk_window_get_transient_for(messageDialogs().front()), gtkWindow());
    destroyMessageDialogs();
}

TEST_F(LuaCommandsTest, dialogsAndViewCheckTheirCallBeforeTheyStart) {
    install(R"LUA(
report(select(2, pcall(app.refreshPage)))
function initUi()
    report(select(2, pcall(app.openDialog, 'text', { 'Yes', {} }, 'answer')))
    report(select(2, pcall(app.openDialog, 'text', { 'Yes' }, {})))
end
)LUA");
    const Lines lines = output();
    ASSERT_EQ(lines.size(), 3u);
    EXPECT_NE(lines[0].find("window"), std::string::npos) << lines[0];
    EXPECT_NE(lines[1].find("string expected, got table"), std::string::npos) << lines[1];
    EXPECT_NE(lines[2].find("string expected, got table"), std::string::npos) << lines[2];
    EXPECT_TRUE(messageDialogs().empty());
}

/// Finds a widget with this builder id below the widget
GtkWidget* findById(GtkWidget* widget, const std::string& id) {
    const char* name = gtk_buildable_get_buildable_id(GTK_BUILDABLE(widget));
    if (name && id == name) {
        return widget;
    }
    for (GtkWidget* w = gtk_widget_get_first_child(widget); w; w = gtk_widget_get_next_sibling(w)) {
        if (GtkWidget* found = findById(w, id)) {
            return found;
        }
    }
    return nullptr;
}

TEST_F(LuaCommandsTest, thePluginManagerHidesButtonsAndReportsSharedKeys) {
    addPlugin("other", "function initUi() app.registerUi{ menu = 'Other', callback = 'x', "
                       "accelerator = '<Control><Alt>F9' } end");
    install("function initUi() app.registerUi{ menu = 'Mine', callback = 'x', toolbarId = 'mine', "
            "accelerator = '<Control><Alt>F9' } end");
    ASSERT_EQ(commandButtons(), Lines{"Mine"});

    control->getPluginController()->showPluginManager();
    pump();
    GtkWindow* manager = nullptr;
    GListModel* windows = gtk_window_get_toplevels();
    for (guint i = 0; i < g_list_model_get_n_items(windows); i++) {
        auto* w = static_cast<GtkWindow*>(g_list_model_get_item(windows, i));
        if (gtk_widget_get_name(GTK_WIDGET(w)) == std::string("pluginDialog")) {
            manager = w;
        }
        g_object_unref(w);
    }
    ASSERT_TRUE(manager);

    std::vector<GtkWidget*> rows;
    for (const char* name: {"calltest", "other"}) {
        std::vector<GtkWidget*> todo{GTK_WIDGET(manager)};
        while (!todo.empty()) {
            GtkWidget* w = todo.back();
            todo.pop_back();
            if (ADW_IS_EXPANDER_ROW(w) && std::string(adw_preferences_row_get_title(ADW_PREFERENCES_ROW(w))) == name) {
                rows.push_back(w);
            }
            for (GtkWidget* c = gtk_widget_get_first_child(w); c; c = gtk_widget_get_next_sibling(c)) {
                todo.push_back(c);
            }
        }
    }
    ASSERT_EQ(rows.size(), 2u);
    GtkWidget* shared = findById(rows[0], "rowSharedKeys");
    ASSERT_TRUE(shared);
    EXPECT_STREQ(adw_action_row_get_subtitle(ADW_ACTION_ROW(shared)),
                 "Ctrl+Alt+F9 is the key of \"Mine\" and of: Other");
    EXPECT_TRUE(gtk_widget_get_visible(findById(rows[0], "imgSharedKeys")));
    GtkWidget* buttons = findById(rows[0], "rowToolbarButtons");
    ASSERT_TRUE(buttons);
    EXPECT_TRUE(gtk_widget_get_visible(buttons));
    EXPECT_FALSE(gtk_widget_get_visible(findById(rows[1], "rowToolbarButtons"))) << "it has no buttons";

    // At once
    adw_switch_row_set_active(ADW_SWITCH_ROW(buttons), false);
    pump();
    EXPECT_EQ(commandButtons(), Lines{});
    EXPECT_EQ(control->getSettings()->getPluginButtonsHidden(),
              control->getPluginController()->find("calltest")->getPath().string());
    gtk_window_destroy(manager);
}

}  // namespace

#endif
