/*
 * Xournal++
 *
 * The page of the preferences with the settings of the plugins
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <functional>  // for function
#include <list>        // for list
#include <memory>      // for shared_ptr, unique_ptr
#include <string>      // for string

#include <adwaita.h>  // for AdwPreferencesWindow

#include "util/Registration.h"      // for Registration
#include "util/raii/AliveFlag.h"    // for AliveFlag
#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr

class Control;
class PluginController;
struct PluginFieldGroup;

/**
 * There is a page only while a plugin which is on has settings. It follows the plugins while the window is open: a
 * group which stays is not touched, so the user can go on in it.
 */
class SettingsDialogPluginTab final {
public:
    /// The page comes behind those which are in the window
    SettingsDialogPluginTab(Control& control, AdwPreferencesWindow* window);
    ~SettingsDialogPluginTab();
    SettingsDialogPluginTab(const SettingsDialogPluginTab&) = delete;
    SettingsDialogPluginTab& operator=(const SettingsDialogPluginTab&) = delete;

    /// Goes to the first setting of the plugin, as soon as the window has a layout
    void showPlugin(const std::string& id);

    /**
     * Stores what the user changed.
     * @param tell gets a sentence for each value which was refused and is not stored
     */
    void store(const std::function<void(const std::string&)>& tell);

private:
    struct Entry;
    /// Makes the groups which are missing and takes away those which are gone
    void update();
    void updatePage();
    void goToPluginToShow();
    void storeEntry(Entry& entry, const std::function<void(const std::string&)>& tell);

    Control& control;
    PluginController& plugins;
    AdwPreferencesWindow* window;
    xoj::util::GObjectSPtr<GtkWidget> page;
    bool pageShown = false;
    std::string pluginToShow;
    int framesToWait = 0;
    guint tickCallback = 0;
    std::list<Entry> entries;  ///< In the order on the page
    xoj::util::Registration changed;
    xoj::util::Registration leaving;
    xoj::util::Registration stored;
    xoj::util::AliveFlag aliveFlag;
};

#endif
