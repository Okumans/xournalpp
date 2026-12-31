/*
 * Xournal++
 *
 * Configuration of a single plugin
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"

#ifdef ENABLE_PLUGINS
#include <functional>  // for function
#include <map>         // for map
#include <memory>  // for unique_ptr
#include <string>  // for string
#include <vector>  // for vector

#include <adwaita.h>
#include <gtk/gtk.h>

#include "util/raii/AliveFlag.h"    // for AliveFlag
#include "util/raii/GSourceURef.h"  // for GSourceURef

class Builder;
class GladeSearchpath;
class PluginController;

namespace xoj::plugin {
class PermissionSet;
}

/// What the dialog shows about the commands of a plugin
struct PluginCommandsInfo {
    bool hasToolbarButtons = false;
    std::vector<std::string> sharedKeys;  ///< See xoj::menu::describeSharedKeys()
};

class PluginDialogEntry {
public:
    /// Adds a row for the plugin to the group
    PluginDialogEntry(PluginController& controller, std::string id, GladeSearchpath* gladeSearchPath,
                      AdwPreferencesGroup* group, std::function<void()> showSettings);
    ~PluginDialogEntry();

public:
    /// Shows the plugin as it is now
    void show(const PluginCommandsInfo& commands);

    /// Move the keyboard focus to the switch
    void focus();

    const std::string& getId() const { return id; }

private:
    void onSwitchToggled();
    /// The rows of the programs which run now, with "Stop"
    void showRunning();
    void askPermissionQuestion(const std::string& pluginName, const xoj::plugin::PermissionSet& requested);

    PluginController& controller;
    std::string id;
    /// Keeps the widgets of the .ui file
    std::unique_ptr<Builder> builder;
    AdwExpanderRow* row = nullptr;
    GtkSwitch* stateSwitch = nullptr;
    AdwSwitchRow* buttonsSwitch = nullptr;
    std::function<void()> showSettings;
    bool showing = false;  ///< show() changes the switches, which is not the user
    struct RunningRow {
        AdwActionRow* row = nullptr;
        GtkButton* stop = nullptr;
    };
    std::map<int, RunningRow> runningRows;  ///< By the number of the process
    xoj::util::GSourceURef refresh;
    xoj::util::AliveFlag aliveFlag;
};
#endif
