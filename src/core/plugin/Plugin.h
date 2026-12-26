/*
 * Xournal++
 *
 * A single Xournal++ Plugin
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <deque>    // for deque
#include <limits>   // for numeric_limits
#include <memory>   // for unique_ptr
#include <set>      // for set
#include <unordered_map>
#include <variant>  // for variant

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <string>   // for string
#include <utility>  // for move
#include <vector>   // for vector

#include <gtk/gtk.h>  // for GtkWidget, GtkWindow

#include "util/raii/AliveFlag.h"  // for AliveFlag
#include "util/raii/GObjectSPtr.h"

#include "ScriptClock.h"
#include "filesystem.h"  // for path

extern "C" {
#include <lua.h>  // for lua_State, lua_close
}

class Plugin;
class Control;
class ToolMenuHandler;
struct KeyEvent;

/// What a callback of a plugin gets: nothing, a mode or button, or a file path
using PluginArgument = std::variant<std::monostate, ptrdiff_t, std::string>;

/// Why Lua is run, which decides what happens while a job blocks the application
enum class PluginCall {
    COMMAND,  ///< A menu entry, toolbar button or key: not run while blocked
    ANSWER,   ///< The answer of a dialog, which the script waits for: run when the block ends
    SETUP,    ///< While the application starts: initUi()
};

struct MenuEntry final {
    MenuEntry() = default;
    MenuEntry(Plugin* plugin, std::string label, std::string callback, ptrdiff_t mode, std::string accelerator,
              std::string parentPath = "", std::string shortcut = ""):
            plugin(plugin),
            label(std::move(label)),
            parentPath(std::move(parentPath)),
            callback(std::move(callback)),
            mode(mode),
            accelerator(std::move(accelerator)),
            shortcut(std::move(shortcut)) {}

    Plugin* plugin = nullptr;                               ///< The Plugin
    std::string label{};                                    ///< Menu display name
    std::string parentPath{};                               ///< Submenu path (e.g., "File/Tools"), empty = root
    std::string callback{};                                 ///< Callback function name
    ptrdiff_t mode{std::numeric_limits<ptrdiff_t>::max()};  ///< mode in which the callback function is run
    /**
     * @brief Accelerator key, see
     *     https://developer.gnome.org/gtk3/stable/gtk3-Keyboard-Accelerators.html#gtk-accelerator-parse
    */
    std::string accelerator{};
    /// Canvas-scoped shortcut, matched after the active page/input handler gets first chance.
    std::string shortcut{};
    guint shortcutKeyval{0};
    GdkModifierType shortcutModifiers{};
    /// Action activated when using the menu entry
    xoj::util::GObjectSPtr<GSimpleAction> action;
};

struct ToolbarButtonEntry final {
    ToolbarButtonEntry() = default;
    ToolbarButtonEntry(Plugin* plugin, std::string description, std::string toolbarId, std::string iconName,
                       std::string callback, ptrdiff_t mode):
            plugin(plugin),
            description(std::move(description)),
            toolbarId(std::move(toolbarId)),
            iconName(std::move(iconName)),
            callback(std::move(callback)),
            mode(mode) {}

    Plugin* plugin = nullptr;
    std::string description{};  ///< description displayed on hovering over the toolbar button
    std::string toolbarId{};    ///< toolbar ID to be used in toolbar.ini
    std::string iconName{};     ///< name of the icon which should be stored as iconName + ".svg"
    std::string callback{};     ///< Callback function name
    ptrdiff_t mode{std::numeric_limits<ptrdiff_t>::max()};  ///< mode in which the callback function is run
    /// Disabled while the plugin cannot be used; the button follows it
    xoj::util::GObjectSPtr<GSimpleAction> action;
};

struct ToolbarPlaceholderEntry final {
    std::string toolbarId;                          ///< prefixed toolbar ID to be used in toolbar.ini
    std::string description;                        ///< description displayed on hovering over the placeholder
    std::string value;                              ///< current value of the placeholder
    class PluginPlaceholderLabel* label = nullptr;  ///< pointer to the label for updates
};

inline std::string getDisplayId(const std::string& toolbarId) {
    constexpr const char* prefix = "Plugin::";
    if (toolbarId.rfind(prefix, 0) == 0) {
        return toolbarId.substr(strlen(prefix));
    }
    return toolbarId;
}

struct LuaDeleter {
    void operator()(lua_State* ptr) const { lua_close(ptr); }
};

class Plugin final {
public:
    Plugin(Control* control, std::string name, fs::path path);
    ~Plugin();

    /// See AliveToken::bind(): for callbacks which may come back after the plugin is gone
    template <class Fn>
    [[nodiscard]] auto bind(Fn fn) const {
        return this->aliveFlag.bind(std::move(fn));
    }

    // Register a placeholder label for the toolbar
    void registerPlaceholder(const std::string& toolbarId, const std::string& description);
    // Update the value of a placeholder label
    void setPlaceholderValue(const std::string& toolbarId, const std::string& value);

public:
    /// Load the plugin script
    void loadScript();

    /// Check if this plugin is valid
    auto isValid() const -> bool;

    /// Register toolbar item and all other UI stuff
    void registerToolbar();

    /**
     * @brief Create a GMenu section for the plugin
     * @param startId next available id
     * @return next available id after this menu is populated
     */
    size_t populateMenuSection(GtkApplicationWindow* win, size_t startId);

    /// Get a model for the GMenu section for the plugin
    inline GMenuModel* getMenuSection() const { return G_MENU_MODEL(menuSection.get()); }

    // Register toolbar button
    void registerToolButton(std::string description, std::string toolbarId, std::string iconName, std::string callback,
                            ptrdiff_t mode);
    // Register all toolbar buttons
    void registerToolButton(ToolMenuHandler* toolMenuHandler);
    void registerPlaceholders(ToolMenuHandler* toolMenuHandler);

    /// Execute menu entry
    void executeMenuEntry(MenuEntry* entry);
    /// Execute the first matching canvas-scoped shortcut
    bool handleKeyPress(const KeyEvent& event);
    // Execute toolbar button
    void executeToolbarButton(ToolbarButtonEntry* entry);

    /// Greys out the menu entries and toolbar buttons while a job blocks the application
    void setCommandsEnabled(bool enabled);

    /// @return the Plugin name
    auto getName() const -> std::string const&;

    /// @return why the plugin cannot be loaded, or an empty string
    auto getLoadProblem() const -> std::string const&;

    /// @return Description of the plugin
    auto getDescription() const -> std::string const&;

    /// Author of the plugin
    auto getAuthor() const -> std::string const&;

    /// Plugin version
    auto getVersion() const -> std::string const&;

    /// @return the path to the plugin folder. Each plugin should have a unique path.
    auto getPath() const -> fs::path const&;

    /// The plugin is enabled
    auto isEnabled() const -> bool;

    /// The plugin is enabled
    void setEnabled(bool lEnabled);

    /// The plugin is default enabled
    auto isDefaultEnabled() const -> bool;

    ///@return Flag to check if init ui is currently running
    auto isInInitUi() const -> bool;

    /// Register a menu item
    /// @param label Menu display name
    /// @param callback Callback function name
    /// @param mode Mode in which callback is run
    /// @param accelerator Accelerator key
    /// @param parentPath Submenu path (e.g., "File/Tools"), empty = root
    /// @param shortcut Canvas-scoped shortcut (e.g., "<Shift>j"), empty = none
    /// @return Internal ID, can e.g. be used to disable the menu
    auto registerMenu(std::string label, std::string callback, ptrdiff_t mode, std::string accelerator,
                      std::string parentPath = "", std::string shortcut = "") -> size_t;

    ///@return The main controller
    auto getControl() const -> Control*;

private:
    /// Load ini file
    void loadIni();

    /// Sets `loadProblem` if "api=" of plugin.ini asks for something which is not there
    void checkApiVersion(const char* api);

    /// Load custom Lua Libraries
    static void registerXournalppLibs(lua_State* luaPtr);

    /// Add the plugin folder to the lua path
    void addPluginToLuaPath();

public:
    /// Get Plugin from lua engine
    static auto getPluginFromLua(lua_State* lua) -> Plugin*;

    /**
     * The only way into the Lua code once the script is loaded. Ends the gestures which hold elements of the document,
     * limits the time and reports an error.
     * @return whether the function ran to its end without an error; false if it was refused or postponed
     */
    bool call(const std::string& fnc, PluginArgument argument = {}, PluginCall kind = PluginCall::COMMAND);

private:
    /// Before a command or an answer: nothing may hold elements of the document
    void prepareUserCall();
    /// Keeps the answer until the application is no longer blocked
    void postpone(const std::string& fnc, PluginArgument argument);
    void runPostponedCalls();
    bool invoke(const std::string& fnc, const PluginArgument& argument);
    /// Runs the function and the `nargs` arguments on top of the stack, with the time limit and the error report
    bool runProtected(int nargs);
    void reportError(const std::string& message);

    xoj::util::AliveFlag aliveFlag;
    Control* control;                                      ///< The main controller
    ScriptClock clock;                                     ///< Before `lua`, which uses it until it is closed
    std::unique_ptr<lua_State, LuaDeleter> lua{};          ///< Lua engine
    std::deque<std::pair<std::string, PluginArgument>> postponed;  ///< Answers which wait for the block to end
    std::set<std::string> reportedErrors;                          ///< Each is shown once per action of the user
    std::vector<MenuEntry> menuEntries;                    ///< All registered menu entries
    xoj::util::GObjectSPtr<GMenu> menuSection;             ///< Menu section containing the menu entries
    std::vector<ToolbarButtonEntry> toolbarButtonEntries;  ///< All registered toolbar button entries
    std::unordered_map<std::string, std::unique_ptr<ToolbarPlaceholderEntry>>
            toolbarPlaceholderEntries;  ///< Storage for toolbar placeholder entries

    std::string name;             ///< Plugin name
    std::string description;      ///< Description of the plugin
    std::string author;           ///< Author of the plugin
    std::string version;          ///< Plugin version
    std::string mainfile;         ///< Main plugin script
    std::string loadProblem;      ///< Why the plugin cannot be loaded
    fs::path path;                ///< Plugin root path
    bool enabled = false;         ///< The plugin is enabled
    bool defaultEnabled = false;  ///< The plugin is default enabled
    bool inInitUi = false;        ///< Flag to check if init ui is currently running
    bool valid = false;           ///< Flag if the plugin is valid / correct loaded

    static constexpr auto G_ACTION_NAME_PREFIX = "plugins.action-";
};

#else
struct Plugin final {};  ///< empty struct, since Plugins are not available
#endif
