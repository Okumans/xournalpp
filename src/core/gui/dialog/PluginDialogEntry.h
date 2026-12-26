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
#include <string>      // for string
#include <vector>      // for vector

#include <adwaita.h>
#include <gtk/gtk.h>

class Plugin;
class GladeSearchpath;

/// What the dialog shows about the commands of a plugin
struct PluginCommandsInfo {
    bool hasToolbarButtons = false;
    bool toolbarButtonsHidden = false;
    std::vector<std::string> sharedKeys;  ///< See xoj::menu::describeSharedKeys()
};

class PluginDialogEntry {
public:
    /// Adds a row for the plugin to the group. `onChanged` is called whenever the user flips a switch of the plugin.
    PluginDialogEntry(Plugin* plugin, const PluginCommandsInfo& commands, GladeSearchpath* gladeSearchPath,
                      AdwPreferencesGroup* group, std::function<void()> onChanged);

public:
    void saveSettings(std::string& pluginEnabled, std::string& pluginDisabled, std::string& buttonsHidden);

    /// Whether a switch differs from the state the plugin is currently running with
    bool isChanged() const;

    /// Move the keyboard focus to the switch
    void focus();

    const std::string& getName() const;

private:
    /**
     * Plugin instance
     */
    Plugin* plugin;

    GtkSwitch* stateSwitch;
    AdwSwitchRow* buttonsSwitch;
    bool buttonsHidden;  ///< At present
    std::function<void()> onChanged;
};
#endif
