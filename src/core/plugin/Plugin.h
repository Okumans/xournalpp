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
#include <map>      // for map
#include <memory>   // for unique_ptr, shared_ptr
#include <optional>  // for optional
#include <set>      // for set
#include <unordered_map>
#include <variant>  // for variant

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <string>   // for string
#include <utility>  // for move

#include "util/Registration.h"    // for Registration
#include "util/raii/AliveFlag.h"  // for AliveFlag

#include "ScriptClock.h"
#include "filesystem.h"  // for path

extern "C" {
#include <lua.h>  // for lua_State, lua_close
}

class Plugin;
class Control;
class ToolMenuHandler;
struct CommandSpec;

/// What a callback of a plugin gets: nothing, a mode or button, a file path, or whether a switch is on
using PluginArgument = std::variant<std::monostate, ptrdiff_t, std::string, bool>;

/// A function of a script, kept until this is destroyed. Must not outlive the Lua state
class LuaFunction final {
public:
    /// Takes the function from the top of the stack of `L`, which may be a coroutine of `main`
    LuaFunction(lua_State* main, lua_State* L);
    ~LuaFunction();
    LuaFunction(const LuaFunction&) = delete;
    LuaFunction& operator=(const LuaFunction&) = delete;

    void push(lua_State* L) const;

private:
    lua_State* main;
    int reference;
};

/// What a script gives as a callback: the name of a global function, or a function
using PluginCallback = std::variant<std::string, std::shared_ptr<const LuaFunction>>;

/// Why Lua is run, which decides what happens while a job blocks the application
enum class PluginCall {
    COMMAND,  ///< A menu entry, toolbar button or key: not run while blocked
    ANSWER,   ///< The answer of a dialog, which the script waits for: run when the block ends
    SETUP,    ///< While the application starts: initUi()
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

    void registerPlaceholders(ToolMenuHandler* toolMenuHandler);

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

    /**
     * Adds a command of app.registerUi(). It may have an id only the program knows
     * @param spec without id, group and run
     * @param callback Name of the callback function
     * @param mode is given to the callback, if there is one
     * @return the number of commands which were added in this way before
     */
    size_t registerUi(CommandSpec spec, std::string callback, std::optional<ptrdiff_t> mode);

    /**
     * Adds a command
     * @param spec with the id the script uses, without group and run
     * @param callback gets the new state if the command is a switch
     * @return the id with the name of the plugin, or an empty string if there is a command with it already
     */
    std::string addCommand(CommandSpec spec, PluginCallback callback);
    /// @return false if this plugin has no such command
    bool removeCommand(const std::string& id);
    bool hasCommand(const std::string& id) const { return commands.contains(id); }

    /// The CommandGroup::id of the commands of this plugin
    std::string getCommandGroup() const;

    /// The image if `name` is a file in the folder of the plugin, else an empty string
    std::string findImage(const std::string& name) const;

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
    bool call(const PluginCallback& fnc, PluginArgument argument = {}, PluginCall kind = PluginCall::COMMAND);

    /// The state on which the script was started
    lua_State* getLuaState() const { return lua.get(); }

private:
    /// Before a command or an answer: nothing may hold elements of the document
    void prepareUserCall();
    /// Keeps the answer until the application is no longer blocked
    void postpone(const PluginCallback& fnc, PluginArgument argument);
    void runPostponedCalls();
    bool invoke(const PluginCallback& fnc, const PluginArgument& argument);
    void addToRegistry(CommandSpec spec, std::string id);
    /// Runs the function and the `nargs` arguments on top of the stack, with the time limit and the error report
    bool runProtected(int nargs);
    void reportError(const std::string& message);

    xoj::util::AliveFlag aliveFlag;
    Control* control;                                      ///< The main controller
    ScriptClock clock;                                     ///< Before `lua`, which uses it until it is closed
    std::unique_ptr<lua_State, LuaDeleter> lua{};          ///< Lua engine
    std::deque<std::pair<PluginCallback, PluginArgument>> postponed;  ///< Answers which wait for the block to end
    std::set<std::string> reportedErrors;                             ///< Each is shown once per action of the user
    std::map<std::string, xoj::util::Registration> commands;          ///< By their id
    size_t uiEntries = 0;                                             ///< See registerUi()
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
};

#else
struct Plugin final {};  ///< empty struct, since Plugins are not available
#endif
