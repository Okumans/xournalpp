/*
 * Xournal++
 *
 * Plugins as the user installs them: found by the PluginController of the window
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <fstream>
#include <string>
#include <vector>

#include <adwaita.h>
#include <gtest/gtest.h>

#include "../control/ToolFixture.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/menus/MenuIndex.h"
#include "gui/toolbarMenubar/AbstractToolItem.h"
#include "gui/toolbarMenubar/ToolMenuHandler.h"

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

using Lines = std::vector<std::string>;

inline std::vector<GtkWindow*> messageDialogs() {
    std::vector<GtkWindow*> result;
    GListModel* windows = gtk_window_get_toplevels();
    for (guint i = 0; i < g_list_model_get_n_items(windows); i++) {
        auto* w = static_cast<GtkWindow*>(g_list_model_get_item(windows, i));
        if (ADW_IS_MESSAGE_DIALOG(w)) {
            result.push_back(w);
        }
        g_object_unref(w);
    }
    return result;
}

inline void destroyMessageDialogs() {
    for (GtkWindow* dialog: messageDialogs()) {
        gtk_window_destroy(dialog);
    }
    ToolFixture::pump();
}

/**
 * The menu, the toolbar and the keys of the canvas are those of the application. The scripts can call report(text),
 * which adds a line to what output() returns.
 */
class InstalledPluginTest: public ::testing::Test, public ToolFixture {
protected:
    /// Puts a plugin into the folder of the user. Before start()
    void addPlugin(const std::string& name, const std::string& script, const std::string& ini = "",
                   bool defaultEnabled = true) {
        const fs::path plugins = Util::getConfigSubfolder("plugins");
        ASSERT_NE(plugins.string().find("xournalpp-test-xdg"), std::string::npos);
        const fs::path folder = plugins / name;
        fs::create_directories(folder);
        files.push_back(folder);
        if (result.empty()) {
            result = plugins / "report.txt";
            files.push_back(result);
        }
        std::ofstream(folder / "plugin.ini") << "[default]\nenabled=" << (defaultEnabled ? "true" : "false")
                                             << "\n\n[plugin]\nmainfile=main.lua\n"
                                             << ini;
        std::ofstream(folder / "main.lua") << "local resultFile = [==[" << result.string() << "]==]\n"
                                           << "function report(text)\n"
                                           << "  local f = assert(io.open(resultFile, 'a'))\n"
                                           << "  f:write(tostring(text), '\\n')\n"
                                           << "  f:close()\n"
                                           << "end\n"
                                           << script;
    }
    void start(const std::function<void(Settings&)>& savedSettings = {}) {
        destroyMessageDialogs();  // Those of earlier tests
        ToolFixture::setUp(savedSettings);
    }
    void install(const std::string& script, const std::string& ini = "") {
        addPlugin("calltest", script, ini);
        start();
    }
    /// The user's layouts. Before start()
    fs::path writeToolbarIni(const std::string& text) {
        const fs::path file = Util::getConfigFile("toolbar.ini");
        EXPECT_NE(file.string().find("xournalpp-test-xdg"), std::string::npos);
        std::ofstream(file) << text;
        files.push_back(file);
        return file;
    }
    void TearDown() override {
        ToolFixture::tearDown();
        std::error_code ec;
        for (const auto& file: files) {
            fs::remove_all(file, ec);
        }
    }

    Lines output() const {
        Lines lines;
        std::ifstream in(result);
        for (std::string line; std::getline(in, line);) {
            lines.push_back(line);
        }
        return lines;
    }

    GtkWindow* gtkWindow() const { return GTK_WINDOW(window->getWindow()); }

    /// The names of the actions with this accelerator, in the order in which GTK has them
    Lines actionsFor(const char* accelerator) const {
        Lines names;
        char** actions = gtk_application_get_actions_for_accel(app, accelerator);
        for (char** a = actions; a && *a; ++a) {
            names.emplace_back(*a);
        }
        g_strfreev(actions);
        return names;
    }

    std::string menuAction() const {
        const Lines names = actionsFor("<Control><Alt>F9");
        return names.empty() ? "" : names.front();
    }

    /// What activating the menu entry or pressing its accelerator does
    void activateMenuEntry() {
        const std::string name = menuAction();
        ASSERT_EQ(name.rfind("win.", 0), 0u) << name;
        g_action_group_activate_action(G_ACTION_GROUP(gtkWindow()), name.c_str() + 4, nullptr);
        pump();
    }

    bool menuEntryEnabled() const {
        return g_action_group_get_action_enabled(G_ACTION_GROUP(gtkWindow()), menuAction().c_str() + 4);
    }

    /// The buttons of the tool strip
    GtkWidget* toolStrip() const { return window->get("tbTop1"); }

    /// Makes the button of a toolbar item and adds it to the tool strip, as a layout with this name does
    GtkWidget* addToolButton(const std::string& name = "Plugin::calltest") const {
        for (const auto& item: window->getToolMenuHandler()->getToolItems()) {
            if (item->getId() == name) {
                auto button = item->createToolItem(true);
                gtk_box_append(GTK_BOX(toolStrip()), button.get());
                return button.get();
            }
        }
        return nullptr;
    }
    void clickToolButton() {
        GtkWidget* button = addToolButton();
        ASSERT_TRUE(button);
        g_signal_emit_by_name(button, "clicked");
        pump();
    }

    bool pressKey(guint keyval, GdkModifierType state = GdkModifierType(0)) {
        KeyEvent event{};
        event.keyval = keyval;
        event.state = state;
        const bool consumed = xournal->onKeyPressEvent(event);
        pump();
        return consumed;
    }
    void pressShortcut() { pressKey(GDK_KEY_j); }

    std::vector<fs::path> files;
    fs::path result;
};

#endif
