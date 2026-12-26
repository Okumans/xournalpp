#include "Plugin.h"

#include <array>      // for array
#include <chrono>     // for duration

#include <glib.h>         // for g_key_file_free, g_warning, g_free

#include "util/PathUtil.h"   // for toGFilename
#include "util/XojMsgBox.h"  // for XojMsgBox

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <utility>  // for move, pair

#include "control/Control.h"                            // for Control
#include "control/commands/CommandRegistry.h"           // for CommandRegistry, CommandSpec
#include "gui/toolbarMenubar/PluginPlaceholderLabel.h"  // for the PlaceholderLabel Plugin
#include "gui/toolbarMenubar/ToolMenuHandler.h"         // for ToolMenuHandler
#include "util/StringUtils.h"                           // for StringUtils
#include "util/i18n.h"                                  // for _
#include "util/raii/CStringWrapper.h"                   // for OwnedCString

#include "config.h"  // for PROJECT_VERSION

extern "C" {
#include <lauxlib.h>  // for luaL_Reg, luaL_newstate, luaL_requiref
#include <lua.h>      // for lua_getglobal, lua_getfield, lua_setf...
#include <lualib.h>   // for luaL_openlibs
}

#include "luapi_application.h"  // for luaopen_app

/*
 ** these libs are loaded by lua.c and are readily available to any Lua
 ** program
 */
constexpr std::array loadedlibs{luaL_Reg{"app", luaopen_app}, luaL_Reg{"xoj", luaopen_xoj}};

namespace {

/// The most different errors of a plugin which get a dialog
constexpr size_t MAX_REPORTED_ERRORS = 20;

/// What a layout in toolbar.ini puts before the name of a button of a plugin: a built-in one may have the same name
constexpr const char* TOOLBAR_PREFIX = "Plugin::";

/// Looks the function up inside the protected call: a script may make reading a global raise an error
int callGlobal(lua_State* L) {
    lua_getglobal(L, lua_tostring(L, 1));
    lua_replace(L, 1);
    lua_call(L, lua_gettop(L) - 1, 0);
    return 0;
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

LuaFunction::LuaFunction(lua_State* main, lua_State* L): main(main), reference(luaL_ref(L, LUA_REGISTRYINDEX)) {}

LuaFunction::~LuaFunction() { luaL_unref(main, LUA_REGISTRYINDEX, reference); }

void LuaFunction::push(lua_State* L) const { lua_rawgeti(L, LUA_REGISTRYINDEX, reference); }

Plugin::~Plugin() {
    // They hold functions of the script
    commands.clear();
    postponed.clear();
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

std::string Plugin::getCommandGroup() const { return char_cast(path.u8string().c_str()); }

void Plugin::addToRegistry(CommandSpec spec, std::string id) {
    spec.id = id;
    spec.group = {getCommandGroup(), name};
    if (auto registration = control->getCommands().add(std::move(spec))) {
        commands.emplace(std::move(id), std::move(*registration));
    }
}

size_t Plugin::registerUi(CommandSpec spec, std::string callback, std::optional<ptrdiff_t> mode) {
    spec.run = [this, callback = PluginCallback(std::move(callback)), mode]() {
        call(callback, mode ? PluginArgument(*mode) : PluginArgument());
    };
    if (!spec.toolbarName.empty()) {
        spec.toolbarName = TOOLBAR_PREFIX + spec.toolbarName;
    }
    if (auto image = findImage(spec.icon); !image.empty()) {
        spec.icon = std::move(image);
    }
    // A name which addCommand() does not allow. The folder of another plugin may have the same name, though
    const size_t number = uiEntries++;
    std::string id = name + ".#" + std::to_string(number);
    while (control->getCommands().find(id)) {
        id += '#';
    }
    addToRegistry(std::move(spec), std::move(id));
    return number;
}

std::string Plugin::addCommand(CommandSpec spec, PluginCallback callback) {
    std::string id = name + "." + spec.id;
    if (control->getCommands().find(id)) {
        return "";
    }
    if (spec.checked) {
        spec.run = [this, id, callback = std::move(callback)]() {
            const Command* command = control->getCommands().find(id);
            const bool checked = command && command->spec.checked.value_or(false);
            if (!call(callback, checked)) {
                control->getCommands().setChecked(id, !checked);
            }
        };
    } else {
        spec.run = [this, callback = std::move(callback)]() { call(callback); };
    }
    if (!spec.toolbarName.empty()) {
        spec.toolbarName = TOOLBAR_PREFIX + id;
    }
    addToRegistry(std::move(spec), id);
    return id;
}

bool Plugin::removeCommand(const std::string& id) { return commands.erase(id) != 0; }

std::string Plugin::findImage(const std::string& name) const {
    const bool isImage = StringUtils::endsWith(name, ".svg") || StringUtils::endsWith(name, ".png");
    if (!isImage || name.find("..") != std::string::npos) {
        return "";
    }
    std::error_code error;
    const auto file = fs::absolute(path, error) / fs::path(name).relative_path();
    return !error && fs::is_regular_file(file, error) ? char_cast(file.u8string().c_str()) : "";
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

bool Plugin::call(const PluginCallback& fnc, PluginArgument argument, PluginCall kind) {
    if (!this->lua || !this->valid) {
        return false;
    }
    if (kind == PluginCall::ANSWER && (control->isBlocked() || !postponed.empty())) {
        postpone(fnc, std::move(argument));
        return false;
    }
    if (kind == PluginCall::COMMAND && control->isBlocked()) {
        g_message("Plugin \"%s\": a command is not run while the application is busy", name.c_str());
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

void Plugin::postpone(const PluginCallback& fnc, PluginArgument argument) {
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

bool Plugin::invoke(const PluginCallback& fnc, const PluginArgument& argument) {
    lua_State* L = lua.get();
    int nargs = 0;
    if (const auto* function = std::get_if<std::shared_ptr<const LuaFunction>>(&fnc)) {
        (*function)->push(L);
    } else {
        lua_pushcfunction(L, callGlobal);
        lua_pushstring(L, std::get<std::string>(fnc).c_str());
        ++nargs;
    }
    if (const auto* mode = std::get_if<ptrdiff_t>(&argument)) {
        lua_pushinteger(L, *mode);
        ++nargs;
    } else if (const auto* text = std::get_if<std::string>(&argument)) {
        lua_pushlstring(L, text->data(), text->size());
        ++nargs;
    } else if (const auto* on = std::get_if<bool>(&argument)) {
        lua_pushboolean(L, *on);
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
        control->runWhenWindowIsShown(
                [name = name, message]() { XojMsgBox::showPluginMessage(name, message, true); });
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
