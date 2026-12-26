#include "Plugin.h"

#include <algorithm>  // for all_of, min
#include <array>      // for array
#include <chrono>     // for duration

#include <glib.h>  // for g_key_file_free, g_warning, g_free

#include "util/Assert.h"     // for xoj_assert
#include "util/PathUtil.h"   // for toGFilename
#include "util/XojMsgBox.h"  // for XojMsgBox

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <utility>  // for move, pair

#include "control/Control.h"                       // for Control
#include "control/commands/CommandRegistry.h"      // for CommandRegistry, CommandSpec
#include "control/commands/PlaceholderRegistry.h"  // for PlaceholderRegistry
#include "control/events/AppEvents.h"              // for AppEvents
#include "util/StringUtils.h"                      // for StringUtils
#include "util/i18n.h"                             // for _
#include "util/raii/CStringWrapper.h"              // for OwnedCString

#include "config.h"  // for PROJECT_VERSION

extern "C" {
#include <lauxlib.h>  // for luaL_Reg, luaL_newstate, luaL_requiref
#include <lua.h>      // for lua_getglobal, lua_getfield, lua_setf...
#include <lualib.h>   // for luaL_openlibs
}

#include "api/Tables.h"  // for pushChange

#include "luapi_application.h"  // for luaopen_app

/*
 ** these libs are loaded by lua.c and are readily available to any Lua
 ** program
 */
constexpr std::array loadedlibs{luaL_Reg{"app", luaopen_app}, luaL_Reg{"xoj", luaopen_xoj}};

namespace {

/// The most different errors of a plugin which get a dialog
constexpr size_t MAX_REPORTED_ERRORS = 20;

/// How long onUnload() may run
constexpr auto UNLOAD_LIMIT = std::chrono::milliseconds(200);
constexpr auto EVENT_LIMIT = std::chrono::milliseconds(200);
constexpr int MAX_EVENT_FAILURES = 3;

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
    id = this->name;
    loadIni();
}

LuaFunction::LuaFunction(lua_State* main, lua_State* L): main(main), reference(luaL_ref(L, LUA_REGISTRYINDEX)) {}

LuaFunction::~LuaFunction() { luaL_unref(main, LUA_REGISTRYINDEX, reference); }

void LuaFunction::push(lua_State* L) const { lua_rawgeti(L, LUA_REGISTRYINDEX, reference); }

Plugin::~Plugin() {
    // Only happens at the end of the program, when no script can run
    xoj_assert(!clock.isRunning());
    withdraw();
    closeLua();
}

void Plugin::withdraw() {
    closing = true;
    // Answers of dialogs which come later are dropped
    aliveFlag.invalidate();
    // They hold functions of the script
    eventHandlers.clear();
    commands.clear();
    placeholders.clear();
    postponed.clear();
    for (auto& ref: std::exchange(dialogs, {})) {
        if (auto* window = static_cast<GtkWindow*>(g_weak_ref_get(ref.get()))) {
            gtk_window_destroy(window);
            g_object_unref(window);
        }
    }
}

void Plugin::closeLua() {
    // Closing runs the finalizers of the script
    clock.enter();
    lua.reset();
    clock.leave();
}

bool Plugin::unload() {
    if (clock.isRunning() || closing) {
        return false;
    }
    // It is going away: nothing to ask for any more
    host = nullptr;
    // A running erase or another gesture ends first
    control->endGesturesHoldingElements();
    runOnUnload();
    const bool keepState = hasOwnWindows();
    withdraw();
    if (!keepState) {
        closeLua();
    }
    return true;
}

void Plugin::runOnUnload() {
    if (!lua || !valid) {
        return;
    }
    lua_pushglobaltable(lua.get());
    lua_pushliteral(lua.get(), "onUnload");
    lua_rawget(lua.get(), -2);
    const bool hasIt = lua_isfunction(lua.get(), -1);
    lua_pop(lua.get(), 2);
    if (!hasIt) {
        return;
    }
    const auto limit = clock.getLimit();
    clock.setLimit(std::min<ScriptClock::Clock::duration>(limit, UNLOAD_LIMIT));
    invoke("onUnload", {});
    clock.setLimit(limit);
}

bool Plugin::hasOwnWindows() const {
    if (!lua) {
        return false;
    }
    lua_State* L = lua.get();
    const int top = lua_gettop(L);
    lua_getfield(L, LUA_REGISTRYINDEX, "_LOADED");
    bool found = false;
    if (lua_istable(L, -1)) {
        for (const char* library: {"lgi", "LuaGObject"}) {
            lua_pushstring(L, library);
            lua_rawget(L, top + 1);
            found = found || !lua_isnil(L, -1);
            lua_pop(L, 1);
        }
    }
    lua_settop(L, top);
    return found;
}

void Plugin::closeWithPlugin(GtkWindow* window) {
    if (closing) {
        gtk_window_destroy(window);
        return;
    }
    std::unique_ptr<GWeakRef, void (*)(GWeakRef*)> ref(
            new GWeakRef{}, +[](GWeakRef* r) {
                g_weak_ref_clear(r);
                delete r;
            });
    g_weak_ref_init(ref.get(), window);
    // Those which the user closed are forgotten
    std::erase_if(dialogs, [](const auto& d) {
        gpointer alive = g_weak_ref_get(d.get());
        if (alive) {
            g_object_unref(alive);
        }
        return !alive;
    });
    dialogs.push_back(std::move(ref));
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

void Plugin::addToRegistry(CommandSpec spec, std::string id) {
    if (closing) {
        return;
    }
    spec.id = id;
    spec.group = {this->id, name};
    // What is added while the program starts keeps the order of the plugins when one is loaded again later
    if (loading) {
        spec.place = {CommandPlace::LOADING, rank};
    } else if (inInitUi) {
        spec.place = {CommandPlace::INIT_UI, rank};
    }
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
    std::string id = this->id + ".#" + std::to_string(number);
    while (control->getCommands().find(id)) {
        id += '#';
    }
    addToRegistry(std::move(spec), std::move(id));
    return number;
}

std::string Plugin::addCommand(CommandSpec spec, PluginCallback callback) {
    std::string id = this->id + "." + spec.id;
    if (closing || control->getCommands().find(id)) {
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

    std::string ownId;
    LOAD_FROM_INI(ownId, "plugin", "id");
    if (!ownId.empty()) {
        // The characters of the ids of commands, which begin with this one
        if (std::all_of(ownId.begin(), ownId.end(),
                        [](char c) { return g_ascii_isalnum(c) || c == '-' || c == '_' || c == '.'; })) {
            id = ownId;
        } else {
            g_warning("Plugin \"%s\": \"id=%s\" has other characters than letters, digits, \"-\", \"_\" and \".\"",
                      name.c_str(), ownId.c_str());
        }
    }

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
    if (!this->enabled) {
        return;
    }
    started = true;

    if (mainfile.empty() || mainfile.find("..") != std::string::npos) {
        g_warning("Plugin \"%s\" contains unsupported path \"%s\"", name.c_str(), mainfile.c_str());
        loadProblem = FS(_F("The plugin \"{1}\" was not loaded: its plugin.ini does not name a script in its folder.") %
                         name);
        this->valid = false;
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
        loadProblem = errMsg;
        this->valid = false;
        return;
    }

    // Register Plugin object to Lua instance
    lua_pushlightuserdata(lua.get(), this);
    lua_setfield(lua.get(), LUA_REGISTRYINDEX, "Xournalpp_Plugin");

    registerXournalppLibs(lua.get());

    addPluginToLuaPath();

    // Run the loaded Lua script
    loading = true;
    const bool ran = runProtected(0);
    loading = false;
    if (!ran) {
        g_warning("Could not run plugin Lua file: \"%s\"", char_cast(luafile.u8string().c_str()));
        this->valid = false;
        // What it added before it failed cannot be used
        eventHandlers.clear();
        commands.clear();
        placeholders.clear();
        return;
    }
}

bool Plugin::call(const PluginCallback& fnc, PluginArgument argument, PluginCall kind) {
    if (!this->lua || !this->valid || closing) {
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
    while (!postponed.empty() && !control->isBlocked() && !closing) {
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

int Plugin::addEventHandler(xoj::events::Event event, std::shared_ptr<const LuaFunction> run) {
    if (closing) {
        return 0;
    }
    const int handler = ++lastEventHandler;
    auto subscription = control->getEvents().subscribe(
            event,
            {[this, handler, event](const xoj::events::ChangeSet& set) { deliverEvent(handler, event, set); },
             [this, handler]() {
                 reportError(FS(_F("The plugin \"{1}\" kept changing things in answer to its own changes. It was "
                                   "stopped until it is loaded again.") %
                                name));
                 eventHandlers.erase(handler);
             }});
    eventHandlers.emplace(handler, EventHandler{std::move(run), std::move(subscription)});
    return handler;
}

void Plugin::deliverEvent(int handler, xoj::events::Event event, const xoj::events::ChangeSet& set) {
    auto it = eventHandlers.find(handler);
    if (!lua || !valid || closing || it == eventHandlers.end()) {
        return;
    }
    // It may remove itself
    const auto function = it->second.run;
    const bool alreadyFailed = it->second.failures > 0;
    lua_State* L = lua.get();
    function->push(L);
    if (!xoj::plugin::api::pushChange(L, control, event, set, id)) {
        lua_pop(L, 1);
        return;
    }
    const auto limit = clock.getLimit();
    clock.setLimit(std::min<ScriptClock::Clock::duration>(limit, EVENT_LIMIT));
    const bool ok = runProtected(1, !alreadyFailed);
    clock.setLimit(limit);

    it = eventHandlers.find(handler);
    if (it == eventHandlers.end()) {
        return;
    }
    if (ok) {
        it->second.failures = 0;
    } else if (++it->second.failures >= MAX_EVENT_FAILURES) {
        g_warning("Plugin \"%s\": an event handler failed %d times in a row and is switched off", name.c_str(),
                  MAX_EVENT_FAILURES);
        eventHandlers.erase(it);
    }
}

bool Plugin::runProtected(int nargs, bool report) {
    lua_State* L = lua.get();
    // What the script changes is its own
    const xoj::events::AppEvents::Origin origin(control->getEvents(), id);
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
    if (!clock.isRunning() && host) {
        host->scriptReturned(*this);
    }

    if (ok && !stopped) {
        return true;
    }
    if (loading || inInitUi) {
        loadProblem = message;
    }
    if (report) {
        reportError(message);
    } else {
        g_warning("Plugin \"%s\": %s", name.c_str(), message.c_str());
    }
    return false;
}

void Plugin::reportError(const std::string& message) {
    g_warning("Error in Plugin: \"%s\", error: \"%s\"", name.c_str(), message.c_str());
    if (reportedErrors.size() < MAX_REPORTED_ERRORS && reportedErrors.insert(message).second) {
        control->runWhenWindowIsShown([name = name, message]() { XojMsgBox::showPluginMessage(name, message, true); });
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

void Plugin::registerPlaceholder(const std::string& toolbarId, const std::string& description) {
    const std::string prefixedId = TOOLBAR_PREFIX + toolbarId;
    if (closing || placeholders.contains(prefixedId)) {
        return;
    }
    if (auto registration = control->getPlaceholders().add(prefixedId, description)) {
        placeholders.emplace(prefixedId, std::move(*registration));
    }
}

bool Plugin::setPlaceholderValue(const std::string& toolbarId, const std::string& value) {
    const std::string prefixedId =
            StringUtils::startsWith(toolbarId, TOOLBAR_PREFIX) ? toolbarId : TOOLBAR_PREFIX + toolbarId;
    if (!placeholders.contains(prefixedId)) {
        g_warning("setPlaceholderValue: placeholder id '%s' does not exist", prefixedId.c_str());
        return false;
    }
    control->getPlaceholders().setValue(prefixedId, value);
    return true;
}

#endif
