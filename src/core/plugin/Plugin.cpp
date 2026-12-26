#include "Plugin.h"

#include <algorithm>  // for max
#include <array>      // for array
#include <chrono>     // for duration

#include <gdk/gdk.h>      // for GdkModifierType
#include <glib-object.h>  // for G_CALLBACK, g_signal_connect
#include <glib.h>         // for g_key_file_free, g_warning, g_free

#include "util/Assert.h"     // for xoj_assert
#include "util/PathUtil.h"   // for toGFilename
#include "util/XojMsgBox.h"  // for XojMsgBox

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <utility>  // for move, pair

#include "control/Control.h"                            // for Control
#include "gui/inputdevices/InputEvents.h"               // for KeyEvent
#include "gui/toolbarMenubar/PluginPlaceholderLabel.h"  // for the PlaceholderLabel Plugin
#include "gui/toolbarMenubar/ToolMenuHandler.h"         // for ToolMenuHandler
#include "util/i18n.h"                                  // for _
#include "util/raii/CStringWrapper.h"                   // for OwnedCString
#include "util/raii/GObjectSPtr.h"

#include "config.h"  // for PROJECT_VERSION

extern "C" {
#include <lauxlib.h>  // for luaL_Reg, luaL_newstate, luaL_requiref
#include <lua.h>      // for lua_getglobal, lua_getfield, lua_setf...
#include <lualib.h>   // for luaL_openlibs
}

#include "PluginShortcut.h"     // for parseShortcut, matchesShortcut
#include "luapi_application.h"  // for luaopen_app

/*
 ** these libs are loaded by lua.c and are readily available to any Lua
 ** program
 */
constexpr std::array loadedlibs{luaL_Reg{"app", luaopen_app}, luaL_Reg{"xoj", luaopen_xoj}};

namespace {

/// The most different errors of a plugin which get a dialog
constexpr size_t MAX_REPORTED_ERRORS = 20;

/// Looks the function up inside the protected call: a script may make reading a global raise an error
int callGlobal(lua_State* L) {
    lua_getglobal(L, lua_tostring(L, 1));
    lua_replace(L, 1);
    lua_call(L, lua_gettop(L) - 1, 0);
    return 0;
}

/// MenuEntry and ToolbarButtonEntry use the maximum for "no mode"
PluginArgument modeArgument(ptrdiff_t mode) {
    return mode == std::numeric_limits<ptrdiff_t>::max() ? PluginArgument{} : PluginArgument{mode};
}

/// As tostring() does: also for values with a __tostring metamethod
int toStringOfArgument(lua_State* L) {
    luaL_tolstring(L, 1, nullptr);
    return 1;
}

/**
 * The text of the error value on top of the stack. A script may raise any value, for example a table, for which
 * lua_tostring() returns NULL.
 */
std::string errorMessage(lua_State* L) {
    lua_pushcfunction(L, toStringOfArgument);
    lua_pushvalue(L, -2);
    // Protected: a __tostring metamethod may raise an error itself
    const bool converted = lua_pcall(L, 1, 1, 0) == LUA_OK;
    const char* text = converted ? lua_tostring(L, -1) : nullptr;
    std::string message = text ? text : "(the error value cannot be shown)";
    lua_pop(L, 1);
    return message;
}

}  // namespace

Plugin::Plugin(Control* control, std::string name, fs::path path):
        control(control), name(std::move(name)), path(std::move(path)) {
    loadIni();
}

Plugin::~Plugin() {
    for (auto& m: menuEntries) {
        if (m.action) {
            g_signal_handlers_disconnect_by_data(m.action.get(), &m);
        }
    }
    // Closing runs the finalizers of the script
    clock.enter();
    lua.reset();
    clock.leave();
}

auto Plugin::getPluginFromLua(lua_State* lua) -> Plugin* {
    if (!lua) {
        return nullptr;
    }
    lua_getfield(lua, LUA_REGISTRYINDEX, "Xournalpp_Plugin");

    if (lua_islightuserdata(lua, -1)) {
        auto* data = static_cast<Plugin*>(lua_touserdata(lua, -1));
        lua_pop(lua, 1);
        return data;
    }

    lua_pop(lua, 1);
    return nullptr;
}

void Plugin::registerToolbar() {
    if (!this->valid || !this->enabled || !this->lua) {
        return;
    }

    inInitUi = true;

    lua_pushglobaltable(lua.get());
    lua_pushliteral(lua.get(), "initUi");
    lua_rawget(lua.get(), -2);
    const bool hasInitUi = lua_isfunction(lua.get(), -1);
    lua_pop(lua.get(), 2);
    if (hasInitUi) {
        if (call("initUi", {}, PluginCall::SETUP)) {
            g_message("Plugin \"%s\" UI initialized", name.c_str());
        } else {
            g_warning("Plugin \"%s\" init failed!", name.c_str());
        }
    } else {
        g_message("Plugin \"%s\" has no UI init", name.c_str());
    }

    inInitUi = false;
}

size_t Plugin::populateMenuSection(GtkApplicationWindow* win, size_t startId) {
    if (menuEntries.empty() || !this->enabled) {
        // No entries - nothing to do
        return startId;
    }

    constexpr char PATH_SEP = '/';

    // The menu should never be populated twice.
    // If this assert ever fails, do not recreate the GSimpleAction's below
    xoj_assert(!menuSection);

    this->menuSection.reset(g_menu_new(), xoj::util::adopt);

    // Non-owning map from parent path to submenu GMenu
    std::map<std::string, GMenu*> submenuMap;
    GMenu* const rootMenu = menuSection.get();
    submenuMap[""] = rootMenu;

    auto normalizePath = [](const std::string& path) {
        std::string normalized;
        normalized.reserve(path.size());

        bool lastWasSep = true;
        for (char c: path) {
            if (c == PATH_SEP) {
                if (!lastWasSep) {
                    normalized += c;
                }
                lastWasSep = true;
            } else {
                normalized += c;
                lastWasSep = false;
            }
        }

        if (!normalized.empty() && normalized.back() == PATH_SEP) {
            normalized.pop_back();
        }

        return normalized;
    };

    // Helper to get or create parent menu for a given path
    auto getOrCreateParent = [&submenuMap, rootMenu](auto& self, const std::string& parentPath) -> GMenu* {
        if (parentPath.empty()) {
            return rootMenu;
        }

        auto it = submenuMap.find(parentPath);
        if (it != submenuMap.end()) {
            return it->second;
        }

        size_t sep = parentPath.rfind(PATH_SEP);
        std::string parentPrefix = sep == std::string::npos ? std::string() : parentPath.substr(0, sep);
        std::string segment = sep == std::string::npos ? parentPath : parentPath.substr(sep + 1);

        GMenu* parentMenu = self(self, parentPrefix);
        xoj::util::GObjectSPtr<GMenu> submenu(g_menu_new(), xoj::util::adopt);
        xoj::util::GObjectSPtr<GMenuItem> item(g_menu_item_new_submenu(segment.c_str(), G_MENU_MODEL(submenu.get())),
                                               xoj::util::adopt);
        g_menu_append_item(parentMenu, item.get());
        submenuMap[parentPath] = submenu.get();
        return submenu.get();
    };

    for (auto& m: menuEntries) {
        GMenu* parentMenu = getOrCreateParent(getOrCreateParent, normalizePath(m.parentPath));

        std::string actionName = G_ACTION_NAME_PREFIX;
        actionName += std::to_string(startId++);
        m.action.reset(g_simple_action_new(actionName.c_str(), nullptr), xoj::util::adopt);

        actionName = "win." + actionName;
        xoj::util::GObjectSPtr<GMenuItem> entry(g_menu_item_new(m.label.c_str(), actionName.c_str()), xoj::util::adopt);

        g_menu_append_item(parentMenu, entry.get());

        // This might fail, when the vector reallocates, but then the order of initialisation is violated
        g_signal_connect(
                m.action.get(), "activate",
                G_CALLBACK(+[](GSimpleAction*, GVariant*, MenuEntry* me) { me->plugin->executeMenuEntry(me); }), &m);

        g_action_map_add_action(G_ACTION_MAP(win), G_ACTION(m.action.get()));

        if (!m.accelerator.empty()) {
            const char* accels[2] = {m.accelerator.c_str(), nullptr};
            gtk_application_set_accels_for_action(gtk_window_get_application(GTK_WINDOW(win)), actionName.c_str(),
                                                  accels);
        }
    }
    return startId;
}

void Plugin::executeMenuEntry(MenuEntry* entry) { call(entry->callback, modeArgument(entry->mode)); }

bool Plugin::handleKeyPress(const KeyEvent& event) {
    if (!this->enabled) {
        return false;
    }

    for (auto& entry: menuEntries) {
        if (entry.shortcutKeyval == 0 ||
            !xoj::plugin::matchesShortcut({entry.shortcutKeyval, entry.shortcutModifiers}, event.keyval, event.state)) {
            continue;
        }

        // Consume a matched shortcut even if the Lua callback reports an error. Otherwise the key could fall through
        // to an unrelated built-in action after the plugin has already shown its error dialog.
        call(entry.callback, modeArgument(entry.mode));
        return true;
    }

    return false;
}

auto Plugin::registerMenu(std::string label, std::string callback, ptrdiff_t mode, std::string accelerator,
                          std::string parentPath, std::string shortcut) -> size_t {
    menuEntries.emplace_back(this, std::move(label), std::move(callback), mode, std::move(accelerator),
                             std::move(parentPath), std::move(shortcut));

    auto& entry = menuEntries.back();
    if (auto parsed = xoj::plugin::parseShortcut(entry.shortcut)) {
        entry.shortcutKeyval = parsed->keyval;
        entry.shortcutModifiers = parsed->modifiers;
    }

    return menuEntries.size() - 1;
}

void Plugin::registerToolButton(ToolMenuHandler* toolMenuHandler) {
    if (toolbarButtonEntries.empty() || !this->enabled) {
        // No entries - nothing to do
        return;
    }

    for (auto&& t: toolbarButtonEntries) {
        g_message("Add toolbar button with id: %s and icon: %s", t.toolbarId.c_str(), t.iconName.c_str());
        if (!t.action) {
            t.action.reset(g_simple_action_new("plugin-button", nullptr), xoj::util::adopt);
        }
        toolMenuHandler->addPluginItem(&t);
    }
}

void Plugin::executeToolbarButton(ToolbarButtonEntry* entry) { call(entry->callback, modeArgument(entry->mode)); }

void Plugin::setCommandsEnabled(bool commandsEnabled) {
    auto apply = [commandsEnabled](const auto& entry) {
        if (entry.action) {
            g_simple_action_set_enabled(entry.action.get(), commandsEnabled);
        }
    };
    std::for_each(menuEntries.begin(), menuEntries.end(), apply);
    std::for_each(toolbarButtonEntries.begin(), toolbarButtonEntries.end(), apply);
}

void Plugin::registerToolButton(std::string description, std::string toolbarId, std::string iconName,
                                std::string callback, ptrdiff_t mode) {
    if (toolbarId == "") {
        return;
    }
    toolbarId = "Plugin::" + toolbarId;  // In order to avoid name collisions with built in toolbar id's.
    toolbarButtonEntries.emplace_back(this, std::move(description), std::move(toolbarId), std::move(iconName),
                                      std::move(callback), mode);
}

auto Plugin::getControl() const -> Control* { return control; }

void Plugin::loadIni() {
    GKeyFile* config = g_key_file_new();
    g_key_file_set_list_separator(config, ',');

    auto filename = path / "plugin.ini";
    if (!g_key_file_load_from_file(config, Util::toGFilename(filename).c_str(), G_KEY_FILE_NONE, nullptr)) {
        g_key_file_free(config);
        return;
    }

    auto LOAD_FROM_INI = [config](auto& target, char const* group, char const* key) {
        char* value = g_key_file_get_string(config, group, key, nullptr);
        if (value != nullptr) {
            target = value;
            g_free(value);
        }
    };

    LOAD_FROM_INI(author, "about", "author");
    LOAD_FROM_INI(version, "about", "version");
    LOAD_FROM_INI(description, "about", "description");

    if (version == "<xournalpp>") {
        version = PROJECT_VERSION;
    }

    LOAD_FROM_INI(mainfile, "plugin", "mainfile");

    std::string defaultEnabledStr;
    LOAD_FROM_INI(defaultEnabledStr, "default", "enabled");

    defaultEnabled = defaultEnabledStr == "true";
    enabled = defaultEnabled;

    // The version of the interface the script is written for. An empty "api=" is wrong too
    const auto api = xoj::util::OwnedCString::assumeOwnership(g_key_file_get_string(config, "plugin", "api", nullptr));
    if (api.get() != nullptr) {
        checkApiVersion(api.get());
    }

    // Seconds a call may run for, if the script needs more than the usual
    if (const double seconds = g_key_file_get_double(config, "plugin", "timeLimit", nullptr); seconds > 0) {
        clock.setLimit(
                std::chrono::duration_cast<ScriptClock::Clock::duration>(std::chrono::duration<double>(seconds)));
    }

    g_key_file_free(config);

    this->valid = true;
}

void Plugin::checkApiVersion(const char* api) {
    gint64 version = 0;
    if (!g_ascii_string_to_signed(api, 10, 1, G_MAXINT, &version, nullptr)) {
        loadProblem = FS(_F("The plugin \"{1}\" was not loaded: \"api={2}\" in its plugin.ini is not a version of the "
                            "plugin interface. This version of Xournal++ has the versions 1 to {3}.") %
                         name % api % xoj::plugin::API_VERSION);
    } else if (version > xoj::plugin::API_VERSION) {
        loadProblem = FS(_F("The plugin \"{1}\" was not loaded: it needs version {2} of the plugin interface, and "
                            "this version of Xournal++ has versions up to {3}. A newer Xournal++ may run it.") %
                         name % version % xoj::plugin::API_VERSION);
    }
}

void Plugin::registerXournalppLibs(lua_State* luaPtr) {
    for (auto const& lib: loadedlibs) {
        luaL_requiref(luaPtr, lib.name, lib.func, 1);
        // remove lib
        lua_pop(luaPtr, 1);
    }
}

void Plugin::addPluginToLuaPath() {
    lua_getglobal(lua.get(), "package");

    // get field "path" from table at top of stack (-1)
    lua_getfield(lua.get(), -1, "path");

    // grab path string from top of stack
    std::string luaPath = lua_tostring(lua.get(), -1);

    // prepend the path of the current plugin
    auto curPath = this->path / "?.lua";
    std::string combinedPath = curPath.string() + ";" + luaPath;

    // get rid of the std::string on the stack we just pushed
    lua_pop(lua.get(), 1);

    // push the new one
    lua_pushstring(lua.get(), combinedPath.c_str());

    // set the field "path" in table at -2 with value at top of stack
    lua_setfield(lua.get(), -2, "path");

    // get rid of package table from top of stack
    lua_pop(lua.get(), 1);
}

void Plugin::loadScript() {
    if (mainfile.empty()) {
        this->valid = false;
        return;
    }

    if (mainfile.find("..") != std::string::npos) {
        g_warning("Plugin \"%s\" contains unsupported path \"%s\"", name.c_str(), mainfile.c_str());
        this->valid = false;
        return;
    }

    if (!this->enabled) {
        return;
    }

    if (!loadProblem.empty()) {
        reportError(loadProblem);
        this->valid = false;
        return;
    }
    // Create Lua state variable
    lua.reset(luaL_newstate());
    clock.install(lua.get());

    // Load Lua libraries
    luaL_openlibs(lua.get());

    // Load but don't run the Lua script
    auto luafile = path / mainfile;
    int status = luaL_loadfile(lua.get(), luafile.string().c_str());
    if (status != LUA_OK) {
        const std::string errMsg = errorMessage(lua.get());
        lua_pop(lua.get(), 1);

        // Error out if file can't be read
        g_warning("Could not load plugin Lua file. Error code: %d (syntax error: %s)", status,
                  status == LUA_ERRSYNTAX ? "true" : "false");
        reportError(errMsg);
        this->valid = false;
        return;
    }

    // Register Plugin object to Lua instance
    lua_pushlightuserdata(lua.get(), this);
    lua_setfield(lua.get(), LUA_REGISTRYINDEX, "Xournalpp_Plugin");

    registerXournalppLibs(lua.get());

    addPluginToLuaPath();

    // Run the loaded Lua script
    if (!runProtected(0)) {
        g_warning("Could not run plugin Lua file: \"%s\"", char_cast(luafile.u8string().c_str()));
        this->valid = false;
        return;
    }
}

bool Plugin::call(const std::string& fnc, PluginArgument argument, PluginCall kind) {
    if (!this->lua || !this->valid) {
        return false;
    }
    if (kind == PluginCall::ANSWER && (control->isBlocked() || !postponed.empty())) {
        postpone(fnc, std::move(argument));
        return false;
    }
    if (kind == PluginCall::COMMAND && control->isBlocked()) {
        g_message("Plugin \"%s\": \"%s\" is not run while the application is busy", name.c_str(), fnc.c_str());
        return false;
    }
    if (kind != PluginCall::SETUP) {
        prepareUserCall();
    }
    return invoke(fnc, argument);
}

void Plugin::prepareUserCall() {
    control->endGesturesHoldingElements();
    if (!clock.isRunning()) {
        // The user did something again: if it fails again, they have to see it again
        reportedErrors.clear();
    }
}

void Plugin::postpone(const std::string& fnc, PluginArgument argument) {
    // While answers are waiting, a run of them is already due
    const bool first = postponed.empty();
    postponed.emplace_back(fnc, std::move(argument));
    if (first) {
        control->runWhenUnblocked(bind([this]() { runPostponedCalls(); }));
    }
}

void Plugin::runPostponedCalls() {
    while (!postponed.empty() && !control->isBlocked()) {
        const auto [fnc, argument] = std::move(postponed.front());
        postponed.pop_front();
        prepareUserCall();
        invoke(fnc, argument);
    }
    if (!postponed.empty()) {
        control->runWhenUnblocked(bind([this]() { runPostponedCalls(); }));
    }
}

bool Plugin::invoke(const std::string& fnc, const PluginArgument& argument) {
    lua_State* L = lua.get();
    lua_pushcfunction(L, callGlobal);
    lua_pushstring(L, fnc.c_str());
    int nargs = 1;
    if (const auto* mode = std::get_if<ptrdiff_t>(&argument)) {
        lua_pushinteger(L, *mode);
        ++nargs;
    } else if (const auto* text = std::get_if<std::string>(&argument)) {
        lua_pushlstring(L, text->data(), text->size());
        ++nargs;
    }
    return runProtected(nargs);
}

bool Plugin::runProtected(int nargs) {
    lua_State* L = lua.get();
    clock.enter();
    const bool ok = lua_pcall(L, nargs, 0, 0) == LUA_OK;
    const bool stopped = clock.isExpired();
    // A script which was stopped must not run again for the text of its error
    std::string message;
    if (stopped) {
        message = FS(_F("The script was stopped: it ran for more than {1} seconds") %
                     static_cast<int>(std::chrono::ceil<std::chrono::seconds>(clock.getLimit()).count()));
    } else if (!ok) {
        message = errorMessage(L);
    }
    if (!ok) {
        lua_pop(L, 1);
    }
    clock.leave();

    if (ok && !stopped) {
        return true;
    }
    reportError(message);
    return false;
}

void Plugin::reportError(const std::string& message) {
    g_warning("Error in Plugin: \"%s\", error: \"%s\"", name.c_str(), message.c_str());
    if (reportedErrors.size() < MAX_REPORTED_ERRORS && reportedErrors.insert(message).second) {
        XojMsgBox::showPluginMessage(name, message, true);
    }
}

auto Plugin::getName() const -> std::string const& { return name; }
auto Plugin::getLoadProblem() const -> std::string const& { return loadProblem; }
auto Plugin::getDescription() const -> std::string const& { return description; }
auto Plugin::getAuthor() const -> std::string const& { return author; }
auto Plugin::getVersion() const -> std::string const& { return version; }
auto Plugin::getPath() const -> fs::path const& { return path; }

auto Plugin::isEnabled() const -> bool { return enabled; }
void Plugin::setEnabled(bool lEnabled) { this->enabled = lEnabled; }
auto Plugin::isDefaultEnabled() const -> bool { return defaultEnabled; }

auto Plugin::isInInitUi() const -> bool { return inInitUi; }
auto Plugin::isValid() const -> bool { return valid; }

void Plugin::registerPlaceholders(ToolMenuHandler* toolMenuHandler) {
    if (toolbarPlaceholderEntries.empty() || !this->enabled) {
        // No entries - nothing to do
        return;
    }
    for (auto& pair: toolbarPlaceholderEntries) {
        g_message("Plugin: Adding placeholder to ToolMenuHandler: %s", pair.first.c_str());
        toolMenuHandler->addPluginPlaceholderItem(pair.second.get());
    }
}

void Plugin::registerPlaceholder(const std::string& toolbarId, const std::string& description) {
    std::string prefixedId = "Plugin::" + toolbarId;
    if (toolbarPlaceholderEntries.find(prefixedId) == toolbarPlaceholderEntries.end()) {
        auto entry = std::make_unique<ToolbarPlaceholderEntry>();
        entry->toolbarId = prefixedId;
        entry->description = description;
        entry->value = "";
        entry->label = nullptr;  // Will be set when toolbar is built
        toolbarPlaceholderEntries[prefixedId] = std::move(entry);
    }
}

void Plugin::setPlaceholderValue(const std::string& toolbarId, const std::string& value) {
    std::string prefixedId = toolbarId.rfind("Plugin::", 0) == 0 ? toolbarId : "Plugin::" + toolbarId;
    auto it = toolbarPlaceholderEntries.find(prefixedId);
    if (it != toolbarPlaceholderEntries.end()) {
        it->second->value = value;
        if (it->second->label) {
            it->second->label->setText(value.empty() ? getDisplayId(it->second->toolbarId) : value);
        }
    } else {
        g_warning("setPlaceholderValue: placeholder id '%s' does not exist", prefixedId.c_str());
    }
}

#endif
