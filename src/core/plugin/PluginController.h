/*
 * Xournal++
 *
 * Plugin main controller
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <memory>      // for unique_ptr
#include <optional>    // for optional
#include <string>      // for string
#include <vector>      // for vector

#include "util/CallbackList.h"    // for CallbackList
#include "util/Registration.h"    // for Registration
#include "util/raii/AliveFlag.h"  // for AliveFlag

#include "Plugin.h"
#include "PluginChoices.h"

class Control;

/**
 * Has every plugin which was found, by its id, and switches it on and off while the program runs. A plugin which is on
 * or off is what the user chose and what the settings keep; whether its script runs may follow a moment later, when a
 * call into it has returned.
 */
class PluginController final
#ifdef ENABLE_PLUGINS
        :
        private PluginHost
#endif
{
public:
    explicit PluginController(Control* control);
    ~PluginController();

public:
    /**
     * Register toolbar item and all other UI stuff
     */
    void registerToolbar();

    /// Ends the timers and programs of all plugins, before the application closes
    void stopBackgroundWork();

    /**
     * Show Plugin manager Dialog
     */
    void showPluginManager();

    /// Whether the buttons of this plugin are only in a toolbar where the layout places them
    bool areButtonsHidden(const std::string& id) const;

#ifdef ENABLE_PLUGINS
    /// The ids of the plugins, in the order of their folders' names
    std::vector<std::string> getIds() const;
    /// The plugin as it is now; it is replaced when it is switched on or off. nullptr for an unknown id
    const Plugin* find(const std::string& id) const;

    /// What the user chose
    bool isOn(const std::string& id) const;
    /// False for a plugin which cannot be run at all, see Plugin::getLoadProblem(). setOn() leaves it off
    bool canBeSwitchedOn(const std::string& id) const;
    void setOn(const std::string& id, bool on);
    void setButtonsHidden(const std::string& id, bool hidden);
    /// As process:stop() of the script: ends the program and what it started
    void stopProgram(const std::string& id, int program);
    /// Loads a plugin which is on again, with what its folder has now
    void reload(const std::string& id);
    /// Whether the plugin had windows of its own when it was switched off, so that only a restart removes it all
    bool isRestartAdvised(const std::string& id) const;

    /// Whether this plugin comes from the shipped plugins folder (not the user's folder)
    bool isShipped(const std::string& id) const;
    /// Why the plugin was not started or was stopped because of permissions, or an empty string
    const std::string& getPermissionProblem(const std::string& id) const;
    /// Permissions the user needs to approve before switching on this plugin, or std::nullopt if no question is needed
    std::optional<xoj::plugin::PermissionSet> permissionsNeedingApproval(const std::string& id);
    /// Stores `approved` as allowed for this plugin and switches it on
    void approveAndSetOn(const std::string& id, const xoj::plugin::PermissionSet& approved);

    /// `changed` is called when a plugin was switched on or off, until the result is destroyed
    [[nodiscard]] xoj::util::Registration listen(std::function<void(const std::string& id)> changed);
    /// `leaving` is called before settings of a plugin go, while its functions can still be called
    [[nodiscard]] xoj::util::Registration listenToLeavingFields(
            std::function<void(const PluginFieldGroup& group)> leaving);

private:
    struct Slot {
        xoj::plugin::PluginIdentity identity;  ///< The first copy is in `path`
        xoj::plugin::PluginChoice choice;
        std::string name;
        std::unique_ptr<Plugin> plugin;
        bool shipped = false;
        std::string permissionProblem;
        bool reloadWanted = false;
        bool restartAdvised = false;
        /// Never loaded, and nothing of it is kept in the settings: it has no id of its own
        bool refused = false;
        /// Loaded because the script asked for it: it may not ask again while it is loaded, or it would never end
        bool reloadedByItself = false;
    };

    enum class StartPermission {
        ALLOWED,
        NEEDS_APPROVAL,
        ESCALATED,
    };

    void requestFromScript(Plugin& plugin, PluginRequest request) override;
    void scriptReturned(Plugin& plugin) override;
    void fieldsLeave(Plugin& plugin, const PluginFieldGroup& group) override;
    void fieldsChanged(Plugin& plugin) override;

    Slot* slotOf(const std::string& id);
    const Slot* slotOf(const std::string& id) const;
    Slot* slotOf(const Plugin& plugin);
    std::unique_ptr<Plugin> makePlugin(const Slot& slot, size_t rank);
    /// Decides whether `slot` may start with its current permissions; updates choice/problem and sets `needSave`
    StartPermission checkStartPermissions(Slot& slot, bool wasRunning, bool& needSave);
    /// Loads or unloads the script, so that it is as the user chose. Later, if the script runs at this moment
    void apply(Slot& slot);
    void applyLater(const std::string& id);
    void showPermissionToast(std::string message);
    void save();
    void notify(const std::string& id);

    std::vector<Slot> slots;                       ///< Sorted by name and path, never changed after the start
    std::vector<std::unique_ptr<Plugin>> retired;  ///< Switched off, but their windows are still there
    xoj::util::CallbackList<const std::string&> listeners;
    xoj::util::CallbackList<const PluginFieldGroup&> leavingListeners;
    std::unique_ptr<xoj::plugin::PluginChoices> choices;
    xoj::util::Registration settingsChanged;  ///< The style bar shows some of them
#endif
private:
    /**
     * The main controller
     */
    Control* control;
    xoj::util::AliveFlag aliveFlag;
};
