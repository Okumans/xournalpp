#include "Plugin.h"

#include <algorithm>  // for all_of, min
#include <array>      // for array
#include <chrono>     // for duration

#include <glib.h>  // for g_key_file_free, g_warning, g_free

#include "process/ProgramRules.h"  // for applyProgramRules
#include "util/Assert.h"           // for xoj_assert
#include "util/PathUtil.h"         // for toGFilename
#include "util/XojMsgBox.h"        // for XojMsgBox

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <utility>  // for move, pair

#include "control/Control.h"                       // for Control
#include "control/ToolHandler.h"                   // for ToolHandler
#include "control/commands/CommandRegistry.h"      // for CommandRegistry, CommandSpec
#include "control/commands/PlaceholderRegistry.h"  // for PlaceholderRegistry
#include "control/events/AppEvents.h"              // for AppEvents
#include "control/toolstyle/ToolController.h"      // for ToolController
#include "gui/MainWindow.h"                        // for MainWindow
#include "gui/Toast.h"                             // for showToast
#include "gui/XournalView.h"                       // for XournalView
#include "gui/form/Field.h"                        // for Field
#include "gui/sidebar/Sidebar.h"                   // for Sidebar
#include "gui/sidebar/SidebarTabs.h"               // for SidebarTabs
#include "util/StringUtils.h"                      // for StringUtils
#include "util/i18n.h"                             // for _, _F, FS
#include "util/raii/CStringWrapper.h"              // for OwnedCString

#include "config.h"  // for PROJECT_VERSION

extern "C" {
#include <lauxlib.h>  // for luaL_Reg, luaL_newstate, luaL_requiref
#include <lua.h>      // for lua_getglobal, lua_getfield, lua_setf...
#include <lualib.h>   // for luaL_openlibs
}

#include "api/Tables.h"  // for pushChange

#include "LuaJson.h"               // for pushJson
#include "PluginDocumentWindow.h"  // for PluginDocumentWindow
#include "PluginSettings.h"        // for PluginSettings
#include "ScriptDocument.h"        // for ScriptDocument
#include "ScriptDocuments.h"       // for ScriptDocuments
#include "ScriptError.h"           // for errorMessage
#include "ScriptPanel.h"           // for ScriptPanel
#include "ScriptTool.h"            // for ToolScript, makeScriptTool
#include "luapi_application.h"     // for luaopen_app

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
/// How long an event handler, a timer or onDone of a process may run
constexpr auto CALLBACK_LIMIT = std::chrono::milliseconds(200);
constexpr int MAX_FAILURES = 3;
/// How often it is asked whether a gesture or another call of the script ended
constexpr unsigned BUSY_POLL_MS = 50;
/// What a job may leave behind for Lua to collect whenever it does
constexpr size_t MAX_JOB_GARBAGE = size_t{16} << 20;
constexpr unsigned TOAST_SECONDS = 4;
constexpr glong MAX_TOAST_CHARACTERS = 200;
constexpr int MAX_TOAST_LINES = 5;

/// Calls `fn` once after `ms`; `source` holds it until then
void callAfter(xoj::util::GSourceURef& source, unsigned ms, std::function<void()> fn,
               int priority = G_PRIORITY_DEFAULT) {
    struct Call {
        xoj::util::GSourceURef* source;
        std::function<void()> fn;
    };
    source = g_timeout_add_full(
            priority, ms,
            +[](gpointer data) -> gboolean {
                auto* call = static_cast<Call*>(data);
                call->source->consume();
                call->fn();  // May destroy `source`
                return G_SOURCE_REMOVE;
            },
            new Call{&source, std::move(fn)}, +[](gpointer data) { delete static_cast<Call*>(data); });
}

/// Calls `fn` once, after input and drawing, which come first with any other priority. Does nothing if `source` waits
void callWhenIdle(xoj::util::GSourceURef& source, std::function<void()> fn) {
    if (!source) {
        callAfter(source, 0, std::move(fn), G_PRIORITY_DEFAULT_IDLE);
    }
}

/// What a layout in toolbar.ini puts before the name of a button of a plugin: a built-in one may have the same name
constexpr const char* TOOLBAR_PREFIX = "Plugin::";
/// The command which opens a panel: this and the id of the panel
const std::string PANEL_COMMAND = "panel:";

/// Looks the function up inside the protected call: a script may make reading a global raise an error
int callGlobal(lua_State* L) {
    lua_getglobal(L, lua_tostring(L, 1));
    lua_replace(L, 1);
    lua_call(L, lua_gettop(L) - 1, 0);
    return 0;
}

/// Resolves plugin.ini's mainfile within `folder`; returns std::nullopt if empty or escaping the folder.
std::optional<fs::path> resolveMainfile(const fs::path& folder, const std::string& mainfile, bool restrictSymlinks) {
    if (mainfile.empty()) {
        return std::nullopt;
    }
    if (restrictSymlinks) {
        xoj::plugin::PathCheck check = xoj::plugin::PathCheck::OUTSIDE;
        auto resolved =
                xoj::plugin::resolveInsidePluginFolder(folder, Util::fromGFilename(mainfile.c_str()), &check, false);
        if (check == xoj::plugin::PathCheck::OUTSIDE) {
            return std::nullopt;
        }
        return resolved ? *resolved : (folder / mainfile);
    }
    if (mainfile.find("..") != std::string::npos) {
        return std::nullopt;
    }
    return folder / mainfile;
}

}  // namespace

Plugin::Plugin(Control* control, std::string name, fs::path path):
        control(control), name(std::move(name)), path(std::move(path)) {
    id = this->name;
    loadIni();
}

LuaFunction::LuaFunction(const Plugin& plugin, lua_State* L):
        main(plugin.getWeakLuaState()), reference(luaL_ref(L, LUA_REGISTRYINDEX)) {}

LuaFunction::~LuaFunction() {
    if (const auto L = main.lock()) {
        luaL_unref(L.get(), LUA_REGISTRYINDEX, reference);
    }
}

void LuaFunction::push(lua_State* L) const { lua_rawgeti(L, LUA_REGISTRYINDEX, reference); }

Plugin::~Plugin() {
    // Only happens at the end of the program, when no script can run
    xoj_assert(!clock.isRunning());
    // One which is still there goes without a word: who would be told is going as well
    job.reset();
    if (jobHolds) {
        control->getCommands().setGroupBlocked(id, false);
    }
    withdraw();
    closeLua();
}

void Plugin::withdraw() {
    closing = true;
    // Answers of dialogs which come later are dropped
    aliveFlag.invalidate();
    removeAdditions();
}

void Plugin::removeAdditions() {
    cancelJob();  // First: its last steps may use the rest
    // They hold functions of the script
    fieldGroups.clear();
    pickedInDialogs.clear();
    eventHandlers.clear();
    panels.clear();  // Before their buttons
    commands.clear();
    // None of their functions is called any more, also not the one which ends a gesture
    for (const auto& [_, tool]: tools) {
        tool.script->remove();
    }
    toolSweep.cancel();
    tools.clear();
    placeholders.clear();
    postponed.clear();
    stopBackgroundWork();
    for (auto& ref: std::exchange(dialogs, {})) {
        if (auto* window = static_cast<GtkWindow*>(g_weak_ref_get(ref.get()))) {
            gtk_window_destroy(window);
            g_object_unref(window);
        }
    }
}

void Plugin::closeLua() {
    // Closing runs the finalizers of the script: nobody clicked for them
    const xoj::plugin::PluginCallScope callScope(control, *this, false);
    clock.enter();
    collectorSource.cancel();
    lua.reset();
    clock.leave();
}

bool Plugin::unload() {
    if (clock.isRunning() || closing) {
        return false;
    }
    // Before onUnload(), which must not meet it, nor the next one which whoever is told would start
    unloading = true;
    cancelJob();
    if (host) {
        for (const auto& group: std::vector(fieldGroups)) {
            host->fieldsLeave(*this, *group);
        }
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
    const ScriptClock::OwnLimit limit(clock, UNLOAD_LIMIT);
    invoke("onUnload", {}, false);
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

CommandPlace Plugin::currentPlace() const {
    // What is added while the program starts keeps the order of the plugins when one is loaded again later
    if (loading) {
        return {CommandPlace::LOADING, rank};
    }
    if (inInitUi) {
        return {CommandPlace::INIT_UI, rank};
    }
    return {};
}

std::string Plugin::addTool(xoj::plugin::ToolDefinition definition, std::vector<xoj::form::FormField> ownOptions) {
    if (closing) {
        return "the plugin is being unloaded";
    }
    sweepTools();
    const std::string toolId = definition.id;
    const auto old = tools.find(toolId);
    // The removed one is still there: the new one takes its place when it goes
    const bool replaces = old != tools.end() && old->second.script->isRemoved();
    if (replacements.contains(toolId) || (old != tools.end() && !replaces)) {
        return "there is a tool with this id already";
    }
    if (!replaces && tools.size() >= MAX_TOOLS) {
        return "a plugin has at most 16 tools";
    }
    definition.group = {this->id, name};
    definition.place = currentPlace();
    if (!ownOptions.empty()) {
        PluginFieldGroup group;
        group.fields = std::move(ownOptions);
        group.inPreferences = false;
        if (std::string problem = addFields(group); !problem.empty()) {
            return problem;
        }
        definition.ownOptions = group.number;
    }
    auto script = std::make_shared<xoj::plugin::ToolScript>(*this, std::move(definition));
    if (replaces) {
        replacements.emplace(toolId, PendingTool{std::move(script)});
        return {};
    }
    const char* problem = registerTool(toolId, std::move(script));
    return problem ? problem : "";
}

const char* Plugin::registerTool(const std::string& id, std::shared_ptr<xoj::plugin::ToolScript> script) {
    auto registration = control->getToolHandler()->getToolRegistry().add(xoj::plugin::makeScriptTool(script));
    if (!registration) {
        removeFields(script->definition().ownOptions);
        return "its id cannot be written to the files of the toolbar and the settings";
    }
    tools.emplace(id, ScriptToolEntry{std::move(script), std::move(*registration)});
    return nullptr;
}

bool Plugin::hasTool(const std::string& id) const {
    const auto tool = tools.find(id);
    return replacements.contains(id) || (tool != tools.end() && !tool->second.script->isRemoved());
}

bool Plugin::selectTool(const std::string& id) {
    if (!hasTool(id)) {
        return false;
    }
    if (const auto pending = replacements.find(id); pending != replacements.end()) {
        pending->second.select = true;  // The one which is there now is about to go
    } else {
        control->getToolController().selectTool(std::string_view(id));
    }
    return true;
}

void Plugin::removeTool(const std::string& id) {
    if (const auto pending = replacements.find(id); pending != replacements.end()) {
        const int options = pending->second.script->definition().ownOptions;
        replacements.erase(pending);
        removeFields(options);
        return;
    }
    const auto tool = tools.find(id);
    if (tool == tools.end()) {
        return;
    }
    tool->second.script->remove();
    // Now: the script may add a tool with the same ones
    removeFields(tool->second.script->definition().ownOptions);
    if (toolCalls == 0) {
        sweepTools();
    } else if (!toolSweep) {
        // Not from inside a call of the tool or of its gesture
        struct Call {
            Plugin* plugin;
        };
        toolSweep = g_idle_add_full(
                G_PRIORITY_HIGH,
                +[](gpointer data) -> gboolean {
                    auto* plugin = static_cast<Call*>(data)->plugin;
                    plugin->toolSweep.consume();
                    plugin->sweepTools();
                    return G_SOURCE_REMOVE;
                },
                new Call{this}, +[](gpointer data) { delete static_cast<Call*>(data); });
    }
}

std::string Plugin::addPanel(xoj::plugin::PanelDefinition definition) {
    if (closing) {
        return "the plugin is being unloaded";
    }
    if (panels.contains(definition.id)) {
        return "there is a panel with this id already";
    }
    if (panels.size() >= MAX_PANELS) {
        return "a plugin has at most 4 panels";
    }
    const std::string panelId = definition.id;
    CommandSpec command;
    command.label = FS(_F("Show {1}") % definition.label);
    command.icon = definition.icon;
    command.accelerator = definition.accelerator;
    command.run = [this, panelId]() { showPanel(panelId, Keyboard::TAKE); };

    const auto panel = std::make_shared<xoj::plugin::ScriptPanel>(*this, std::move(definition));
    auto tab = control->getSidebarTabs().add(panel->makeTab(currentPlace()));
    if (!tab) {
        return "there is a panel with this id already";
    }
    panels.emplace(panelId, PanelEntry{panel, std::move(*tab)});
    addToRegistry(std::move(command), PANEL_COMMAND + panelId);
    return {};
}

void Plugin::removePanel(const std::string& id) {
    // Out of the list first: whoever looks at it while the tab goes does not find it
    const auto gone = panels.extract(id);
    if (!gone.empty()) {
        commands.erase(PANEL_COMMAND + id);
    }
}

std::shared_ptr<xoj::plugin::ScriptPanel> Plugin::findPanel(const std::string& id) const {
    const auto it = panels.find(id);
    return it == panels.end() ? nullptr : it->second.panel;
}

void Plugin::showPanel(const std::string& id, Keyboard keyboard) {
    if (Sidebar* sidebar = control->getSidebar(); sidebar && panels.contains(id)) {
        const bool wasThere = sidebar->isShowing(id);
        control->setShowSidebar(true);
        sidebar->selectTab(id);
        if (keyboard == Keyboard::TAKE || !wasThere) {
            sidebar->focusTab();
        }
    }
}

void Plugin::sweepTools() {
    if (toolCalls != 0) {
        return;
    }
    std::erase_if(tools, [](const auto& tool) { return tool.second.script->isRemoved(); });
    for (auto& [id, pending]: std::exchange(replacements, {})) {
        if (!closing && !registerTool(id, std::move(pending.script)) && pending.select) {
            control->getToolController().selectTool(std::string_view(id));
        }
    }
}

void Plugin::addToRegistry(CommandSpec spec, std::string id) {
    if (closing) {
        return;
    }
    spec.id = id;
    spec.group = {this->id, name};
    spec.place = currentPlace();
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
    if (!hasPermission(xoj::plugin::Permission::FILES)) {
        auto resolved = xoj::plugin::resolveInsidePluginFolder(path, Util::fromGFilename(name.c_str()), nullptr, false);
        return resolved ? std::string(char_cast(resolved->u8string().c_str())) : "";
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

    // Permissions declared under [plugin]; missing key counts as everything
    const auto rawPermissions =
            xoj::util::OwnedCString::assumeOwnership(g_key_file_get_string(config, "plugin", "permissions", nullptr));
    const auto rawPrograms =
            xoj::util::OwnedCString::assumeOwnership(g_key_file_get_string(config, "plugin", "programs", nullptr));
    const auto rawEnvironment =
            xoj::util::OwnedCString::assumeOwnership(g_key_file_get_string(config, "plugin", "environment", nullptr));
    permissions = xoj::plugin::PermissionSet::parse(rawPermissions.get(), rawPrograms.get(), rawEnvironment.get());
    if (const std::string problem = permissions.programsProblem(); !problem.empty() && loadProblem.empty()) {
        loadProblem = FS(_F("The plugin \"{1}\" was not loaded: {2}") % name % problem);
    }
    if (!permissions.describeUnknownWarning().empty()) {
        g_warning("Plugin \"%s\": %s", name.c_str(), permissions.describeUnknownWarning().c_str());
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

void Plugin::loadScript() {
    if (!this->enabled) {
        return;
    }
    started = true;

    const auto resolvedMain = resolveMainfile(path, mainfile, !hasPermission(xoj::plugin::Permission::FILES));
    if (!resolvedMain) {
        g_warning("Plugin \"%s\" contains unsupported path \"%s\"", name.c_str(), mainfile.c_str());
        loadProblem = FS(_F("The plugin \"{1}\" was not loaded: its plugin.ini does not name a script in its folder.") %
                         name);
        this->valid = false;
        return;
    }
    const fs::path& luafile = *resolvedMain;

    if (!loadProblem.empty()) {
        reportError(loadProblem);
        this->valid = false;
        return;
    }
    // Create Lua state variable
    lua.reset(luaL_newstate(), lua_close);
    memory.install(lua.get());
    clock.install(lua.get());

    // Register Plugin object before opening libraries: openRestrictedLibraries() uses it
    lua_pushlightuserdata(lua.get(), this);
    lua_setfield(lua.get(), LUA_REGISTRYINDEX, "Xournalpp_Plugin");

    if (control && control->getDocument()) {
        documentWindow = std::make_unique<xoj::plugin::PluginDocumentWindow>(*control);
        document = std::make_unique<xoj::plugin::ScriptDocument>(*control->getDocument(), control->getDocumentEditor(),
                                                                 documentWindow.get(), id);
        documents = std::make_unique<xoj::plugin::ScriptDocuments>(*document);
        xoj::plugin::ScriptDocuments::setFor(lua.get(), documents.get());
    }

    // Load Lua libraries and package searchers according to the plugin's permissions
    xoj::plugin::openRestrictedLibraries(lua.get(), *this);

    // Load but don't run the Lua script (text-only without `everything`)
    const char* mode = hasPermission(xoj::plugin::Permission::EVERYTHING) ? nullptr : "t";
    int status = luaL_loadfilex(lua.get(), Util::toGFilename(luafile).c_str(), mode);
    if (status != LUA_OK) {
        const std::string errMsg = xoj::plugin::errorMessage(lua.get());
        lua_pop(lua.get(), 1);

        // Error out if file can't be read
        g_warning("Could not load plugin Lua file. Error code: %d (syntax error: %s)", status,
                  status == LUA_ERRSYNTAX ? "true" : "false");
        reportError(errMsg);
        loadProblem = errMsg;
        this->valid = false;
        return;
    }

    registerXournalppLibs(lua.get());

    // Run the loaded Lua script
    loading = true;
    const bool ran = runProtected(0, true, false);
    loading = false;
    if (!ran) {
        g_warning("Could not run plugin Lua file: \"%s\"", char_cast(luafile.u8string().c_str()));
        this->valid = false;
        // What it added before it failed cannot be used
        removeAdditions();
        return;
    }
}

bool Plugin::call(const PluginCallback& fnc, PluginArgument argument, PluginCall kind) {
    if (!this->lua || !this->valid || closing) {
        return false;
    }
    const bool isAnswer = (kind == PluginCall::ANSWER || kind == PluginCall::CALLBACK_ANSWER);
    const bool userAsked = (kind == PluginCall::COMMAND || kind == PluginCall::ANSWER);
    if (isAnswer && (isHeld() || !postponed.empty())) {
        postpone(fnc, std::move(argument), userAsked);
        return false;
    }
    if (kind == PluginCall::COMMAND && isHeld()) {
        g_message("Plugin \"%s\": a command is not run while the application or the plugin is busy", name.c_str());
        return false;
    }
    if (kind != PluginCall::SETUP) {
        prepareUserCall();
    }
    return invoke(fnc, argument, userAsked);
}

void Plugin::prepareUserCall() {
    control->endGesturesHoldingElements();
    if (!clock.isRunning()) {
        // The user did something again: if it fails again, they have to see it again
        reportedErrors.clear();
    }
}

void Plugin::postpone(const PluginCallback& fnc, PluginArgument argument, bool userAsked) {
    // While answers are waiting, a run of them is already due
    const bool first = postponed.empty();
    postponed.push_back({fnc, std::move(argument), userAsked});
    if (first) {
        runWhenNotHeld([this]() { runPostponedCalls(); });
    }
}

void Plugin::runPostponedCalls() {
    while (!postponed.empty() && !isHeld() && !closing) {
        const auto item = std::move(postponed.front());
        postponed.pop_front();
        prepareUserCall();
        invoke(item.callback, item.argument, item.userAsked);
    }
    if (!postponed.empty() && !closing) {
        runWhenNotHeld([this]() { runPostponedCalls(); });
    }
}

void Plugin::pushFunction(const PluginCallback& fnc, int& nargs) {
    lua_State* L = lua.get();
    if (const auto* function = std::get_if<std::shared_ptr<const LuaFunction>>(&fnc)) {
        (*function)->push(L);
    } else {
        lua_pushcfunction(L, callGlobal);
        lua_pushstring(L, std::get<std::string>(fnc).c_str());
        ++nargs;
    }
}

namespace {
/// Gets a function and a ScriptCall
int runScriptCall(lua_State* L) {
    const auto& how = *static_cast<const ScriptCall*>(lua_touserdata(L, 2));
    // Lua errors pass through; a C++ exception becomes one outside of the handler
    try {
        lua_pushvalue(L, 1);
        const int nargs = how.arguments ? how.arguments(L) : 0;
        lua_call(L, nargs, how.results);
        if (how.result) {
            how.result(L);
        }
        return 0;
    } catch (const std::exception& e) {
        lua_pushstring(L, e.what());
    }
    return lua_error(L);
}
}  // namespace

bool Plugin::callForUser(const PluginCallback& fnc, std::function<int(lua_State*)> arguments) {
    ScriptCall how;
    how.kind = PluginCall::COMMAND;
    how.arguments = std::move(arguments);
    how.limit = clock.getLimit();
    return call(fnc, how);
}

bool Plugin::call(const PluginCallback& fnc, const ScriptCall& how) {
    const bool isCommand = how.kind == PluginCall::COMMAND;
    const bool notWhileHeld = isCommand || how.kind == PluginCall::GESTURE;
    if (!this->lua || !this->valid || closing || (notWhileHeld && isHeld())) {
        return false;
    }
    if (isCommand) {
        prepareUserCall();
    }
    lua_State* L = lua.get();
    lua_pushcfunction(L, runScriptCall);
    int unused = 0;
    pushFunction(fnc, unused);
    xoj_assert(unused == 0);  // by name: there is no need for that
    lua_pushlightuserdata(L, const_cast<ScriptCall*>(&how));

    std::optional<ScriptClock::OwnLimit> limit;
    if (how.limit) {
        limit.emplace(clock, *how.limit);
    }
    const bool wasReadOnly = std::exchange(readOnly, readOnly || how.readOnly);
    const bool wasChecking = std::exchange(checking, checking || how.kind == PluginCall::CHECK);
    const bool forTool = how.kind == PluginCall::GESTURE;
    const bool forArea = how.kind == PluginCall::DRAW;
    drawingCalls += forArea;
    toolCalls += forTool;
    const bool ok = runProtected(2, true, notWhileHeld && !how.readOnly, how.error);
    toolCalls -= forTool;
    drawingCalls -= forArea;
    readOnly = wasReadOnly;
    checking = wasChecking;
    return ok;
}

void Plugin::reportAgain(const std::string& message) {
    reportedErrors.erase(message);
    reportError(message);
}

bool Plugin::invoke(const PluginCallback& fnc, const PluginArgument& argument, bool userAsked) {
    lua_State* L = lua.get();
    int nargs = 0;
    pushFunction(fnc, nargs);
    if (const auto* mode = std::get_if<ptrdiff_t>(&argument)) {
        lua_pushinteger(L, *mode);
        ++nargs;
    } else if (const auto* text = std::get_if<std::string>(&argument)) {
        lua_pushlstring(L, text->data(), text->size());
        ++nargs;
    } else if (const auto* on = std::get_if<bool>(&argument)) {
        lua_pushboolean(L, *on);
        ++nargs;
    } else if (const auto* values = std::get_if<xoj::json::Object>(&argument)) {
        luaL_checkstack(L, xoj::plugin::JSON_STACK, nullptr);
        xoj::plugin::pushJson(L, {*values});
        ++nargs;
    }
    return runProtected(nargs, true, userAsked);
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
    if (isHeld()) {
        // Minutes may go by: what happens in them is told once
        const auto [held, isFirst] = heldEvents.try_emplace(handler, HeldEvent{event, set});
        if (!isFirst) {
            held->second.set.add(set);
        } else if (heldEvents.size() == 1) {
            runWhenNotHeld([this]() { deliverHeldEvents(); });
        }
        return;
    }
    lua_State* L = lua.get();
    it->second.run->push(L);
    if (!xoj::plugin::api::pushChange(L, control, event, set, id)) {
        lua_pop(L, 1);
        return;
    }
    runRepeatedCallback(eventHandlers, handler, 1, "an event handler");
}

void Plugin::deliverHeldEvents() {
    for (const auto& [handler, held]: std::exchange(heldEvents, {})) {
        deliverEvent(handler, held.event, held.set);  // Waits again if one of them has started a job
    }
}

bool Plugin::runCallback(int nargs, bool report) {
    const ScriptClock::OwnLimit limit(clock, CALLBACK_LIMIT);
    return runProtected(nargs, report);
}

template <class Handlers>
void Plugin::runRepeatedCallback(Handlers& handlers, int id, int nargs, const char* what) {
    // It may remove itself: the function stays, it is on the stack
    const bool ok = runCallback(nargs, handlers.at(id).failures == 0);
    const auto it = handlers.find(id);
    if (it == handlers.end()) {
        return;
    }
    if (ok) {
        it->second.failures = 0;
    } else if (++it->second.failures >= MAX_FAILURES) {
        g_warning("Plugin \"%s\": %s failed %d times in a row and is switched off", name.c_str(), what, MAX_FAILURES);
        handlers.erase(it);
    }
}

bool Plugin::isAliveForCallbacks() const { return lua && valid && !closing && !stoppedBackgroundWork; }

bool Plugin::isFreeForCallbacks() const {
    const MainWindow* win = control->getWindow();
    return isAliveForCallbacks() && !job && !control->isBlocked() && !clock.isRunning() &&
           !(win && win->getXournal()->hasActiveInput());
}

bool Plugin::isHeld() const { return control->isBlocked() || (job && jobHolds); }

void Plugin::runWhenNotHeld(std::function<void()> fn) {
    const auto retry = bind([this, fn = std::move(fn)]() {
        if (isHeld()) {  // By the other one of the two, or by the next job
            runWhenNotHeld(fn);
        } else {
            fn();
        }
    });
    if (job && jobHolds) {
        // Later: a function which waits for the end of a job must not run the script there
        afterJob.push_back([this, retry]() { control->getAliveToken().post(retry); });
    } else {
        control->runWhenUnblocked(retry);
    }
}

bool Plugin::callWhenFree(std::function<void()> fn) {
    if (job) {
        afterJob.push_back(bind(std::move(fn)));
    } else if (control->isBlocked()) {
        control->runWhenUnblocked(bind(std::move(fn)));
    } else {
        return false;
    }
    return true;
}

void Plugin::retryWhenFree(xoj::util::GSourceURef& source, std::function<void()> fn) {
    if (control->isBlocked()) {
        control->runWhenUnblocked(bind(std::move(fn)));
    } else {
        callAfter(source, BUSY_POLL_MS, std::move(fn));
    }
}

int Plugin::addTimer(unsigned intervalMs, std::shared_ptr<const LuaFunction> run) {
    if (closing || stoppedBackgroundWork) {
        return 0;
    }
    const int id = ++lastTimer;
    Timer& timer = timers[id];
    timer.run = std::move(run);
    timer.intervalMs = intervalMs;
    callAfter(timer.source, intervalMs, [this, id]() { fireTimer(id); });
    return id;
}

void Plugin::fireTimer(int id) {
    const auto it = timers.find(id);
    if (!lua || !valid || closing || it == timers.end()) {
        return;
    }
    if (!isFreeForCallbacks()) {
        // Nothing is scheduled meanwhile, so that missed calls do not pile up
        retryWhenFree(it->second.source, [this, id]() { fireTimer(id); });
        return;
    }
    // Held, as the function may remove the timer
    const auto function = it->second.run;
    function->push(lua.get());
    xoj::plugin::api::pushTimer(lua.get(), id);
    runRepeatedCallback(timers, id, 1, "a timer");
    // The interval begins when the function has returned
    if (const auto again = timers.find(id); again != timers.end()) {
        callAfter(again->second.source, again->second.intervalMs, [this, id]() { fireTimer(id); });
    }
}

int Plugin::startProcess(const BackgroundProcess::Request& request, xoj::plugin::ScriptProcess::Functions functions,
                         std::string& error) {
    if (closing || stoppedBackgroundWork) {
        return 0;
    }
    BackgroundProcess::Request allowed = request;
    if (const auto problem = checkProgram(allowed)) {
        error = *problem;
        return 0;
    }
    const int id = ++lastProcess;
    // The processes are destroyed before this object: `this` is there for them
    xoj::plugin::ScriptProcess::Host host;
    host.isFree = [this]() { return isFreeForCallbacks(); };
    host.deliverLater = [this, id](xoj::util::GSourceURef& source) {
        retryWhenFree(source, [this, id]() {
            if (const auto it = processes.find(id); it != processes.end()) {
                it->second->resumeDelivery();
            }
        });
    };
    host.call = [this](const LuaFunction& run, const Piece& piece, bool isLine, bool report) {
        if (!lua || !valid || closing) {
            return true;
        }
        run.push(lua.get());
        lua_pushlstring(lua.get(), piece.text.data(), piece.text.size());
        if (isLine) {
            lua_pushboolean(lua.get(), piece.cut);
        }
        return runCallback(isLine ? 2 : 1, report);
    };
    host.tell = [this](const LuaFunction& run, const BackgroundProcess::Result& result) {
        if (lua && valid && !closing) {
            run.push(lua.get());
            xoj::plugin::api::pushProcessResult(lua.get(), result);
            runCallback(1, true);
        }
    };
    host.over = [this, id]() { processes.erase(id); };
    auto process = xoj::plugin::ScriptProcess::start(allowed, std::move(functions), std::move(host), error);
    if (!process) {
        return 0;
    }
    // Only the name of the file is shown: arguments may be long, and private
    // As text for a label: the name of a file need not be UTF-8
    const auto file =
            xoj::util::OwnedCString::assumeOwnership(g_filename_display_basename(request.argv.front().c_str()));
    process->setStarted(file.get(), g_get_monotonic_time());
    processes.emplace(id, std::move(process));
    return id;
}

std::optional<std::string> Plugin::checkProgram(BackgroundProcess::Request& request) const {
    if (!permissions.limitsPrograms()) {
        return std::nullopt;
    }
    return applyProgramRules(permissions.getPrograms(), permissions.getEnvironment(), request);
}

std::vector<Plugin::RunningProgram> Plugin::getRunningPrograms() const {
    std::vector<RunningProgram> running;
    for (const auto& [id, process]: processes) {
        // One which has ended stays until its plugin is told, which a job can keep waiting for minutes
        if (process->hasEnded()) {
            continue;
        }
        running.push_back({id, process->getName(), process->getStartTime(), process->isStopping()});
    }
    std::sort(running.begin(), running.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    return running;
}

void Plugin::tellPicture(std::shared_ptr<const LuaFunction> run, bool readable) {
    if (closing || stoppedBackgroundWork) {
        return;
    }
    const int id = ++lastPictureAnswer;
    PictureAnswer& answer = pictureAnswers[id];
    answer.run = std::move(run);
    answer.readable = readable;
    // Never at once: the script may still be in xoj.image
    callAfter(answer.source, 0, [this, id]() { deliverPicture(id); });
}

void Plugin::deliverPicture(int id) {
    const auto it = pictureAnswers.find(id);
    if (!lua || !valid || closing || it == pictureAnswers.end()) {
        return;
    }
    if (!isFreeForCallbacks()) {
        retryWhenFree(it->second.source, [this, id]() { deliverPicture(id); });
        return;
    }
    const auto run = std::move(it->second.run);
    const bool readable = it->second.readable;
    pictureAnswers.erase(it);  // The function may read the next one
    run->push(lua.get());
    lua_pushboolean(lua.get(), readable);
    if (readable) {
        lua_pushnil(lua.get());
    } else {
        lua_pushliteral(lua.get(), "the picture cannot be read");
    }
    runCallback(2, true);
}

std::string Plugin::addFields(PluginFieldGroup& group) {
    if (closing) {
        return "the plugin is being unloaded";
    }
    const auto count = std::count_if(fieldGroups.begin(), fieldGroups.end(),
                                     [](const auto& other) { return other->inPreferences; });
    if (group.inPreferences && static_cast<size_t>(count) >= MAX_FIELD_GROUPS) {
        return "a plugin adds at most 16 groups of settings";
    }
    for (const auto& field: group.fields) {
        if (findField(field.field->getId())) {
            return "the setting \"" + field.field->getId() + "\" is in another group";
        }
    }
    group.number = ++lastFieldGroup;
    fieldGroups.push_back(std::make_shared<const PluginFieldGroup>(group));
    if (host) {
        host->fieldsChanged(*this);
    }
    return {};
}

void Plugin::removeFields(int number) {
    const auto isIt = [number](const auto& group) { return group->number == number; };
    const auto it = std::find_if(fieldGroups.begin(), fieldGroups.end(), isIt);
    if (it == fieldGroups.end()) {
        return;
    }
    const auto group = *it;
    if (host) {
        host->fieldsLeave(*this, *group);
    }
    std::erase(fieldGroups, group);
    if (host) {
        host->fieldsChanged(*this);
    }
}

void Plugin::allowPicture(xoj::form::PickedFile file) {
    if (closing) {
        return;
    }
    std::erase_if(pickedInDialogs, [&](const auto& other) { return other.path == file.path; });
    pickedInDialogs.push_back(std::move(file));
}

std::optional<fs::path> Plugin::findPickedPicture(const std::string& path) const {
    std::error_code error;
    const fs::path now = fs::canonical(fs::path(std::u8string(path.begin(), path.end())), error);
    if (error) {
        return std::nullopt;
    }
    for (const auto& file: pickedInDialogs) {
        if (file.path == path && file.real == now) {
            return file.real;
        }
    }
    const xoj::plugin::PluginSettings settings(*control->getSettings(), getId());
    for (const auto& group: fieldGroups) {
        for (const auto& field: group->fields) {
            if (!field.field->isFileToRead()) {
                continue;
            }
            if (const auto real = settings.getPicked(field.field->getId(), path); real && *real == now) {
                return real;
            }
        }
    }
    return std::nullopt;
}

std::shared_ptr<const PluginFieldGroup> Plugin::findGroupOf(std::string_view name) const {
    const auto has = [name](const auto& group) {
        return std::any_of(group->fields.begin(), group->fields.end(),
                           [name](const auto& field) { return field.field->getId() == name; });
    };
    const auto group = std::find_if(fieldGroups.begin(), fieldGroups.end(), has);
    return group == fieldGroups.end() ? nullptr : *group;
}

const xoj::form::Field* Plugin::findField(std::string_view name) const {
    const auto group = findGroupOf(name);
    return group ? group->find(name)->field.get() : nullptr;
}

xoj::json::Value Plugin::getFieldValue(const xoj::form::Field& field) const {
    const auto text = xoj::plugin::PluginSettings(*control->getSettings(), id).get(field.getId());
    const auto stored = text ? xoj::json::parse(*text) : std::nullopt;
    return field.effective(stored ? &*stored : nullptr);
}

std::string Plugin::findRefusal(const PluginFieldGroup& group, const xoj::form::Field& field,
                                const xoj::json::Value& value) const {
    std::string refusal = field.refusal(value);
    const auto* entry = group.find(field.getId());
    if (!refusal.empty() || !entry || !entry->check) {
        return refusal;
    }
    xoj::json::Object values;
    for (const auto& other: group.fields) {
        const bool isIt = other.field->getId() == field.getId();
        values.push_back({other.field->getId(), isIt ? value : getFieldValue(*other.field)});
    }
    const auto check = entry->check;
    return check(value, values);
}

std::string Plugin::storeFieldValue(const xoj::form::Field& field, const xoj::json::Value& value,
                                    const xoj::form::PickedFile* picked) const {
    using Result = xoj::plugin::PluginSettings::Result;
    const std::string& name = field.getId();
    // Also if the value is the old one: a path from the script becomes one of the user
    if (!picked && xoj::form::isSame(value, getFieldValue(field))) {
        return {};
    }
    xoj::plugin::PluginSettings settings(*control->getSettings(), id);
    const bool isDefault = !picked && xoj::form::isSame(value, field.getDefault());
    const Result result = isDefault ? (settings.remove(name) ? Result::CHANGED : Result::UNCHANGED) :
                                      settings.set(name, xoj::json::write(value).value_or(""));
    if (result == Result::CHANGED) {
        control->getEvents().noteSetting(id, name, "");
    } else if (result != Result::UNCHANGED) {
        return _("It is too large to be stored");
    }
    if (picked) {
        settings.notePicked(name, picked->real);
    }
    return {};
}

std::string Plugin::describeRefusal(const xoj::form::Field& field, const std::string& refusal) const {
    return FS(_F("\"{1}\" of {2} was not changed: {3}") % field.getLabel() % name % refusal);
}

void Plugin::showToast(std::string text) {
    if (closing || stoppedBackgroundWork) {
        return;
    }
    const auto valid = xoj::util::OwnedCString::assumeOwnership(g_utf8_make_valid(text.c_str(), -1));
    text = valid.get();
    if (g_utf8_strlen(text.c_str(), -1) > MAX_TOAST_CHARACTERS) {
        const auto cut =
                xoj::util::OwnedCString::assumeOwnership(g_utf8_substring(text.c_str(), 0, MAX_TOAST_CHARACTERS));
        text = std::string(cut.get()) + "\u2026";
    }
    // All of it is shown, on as many lines as it needs: a script could fill the window with line breaks
    int lines = 1;
    for (size_t end = text.find('\n'); end != std::string::npos; end = text.find('\n', end + 1)) {
        if (++lines > MAX_TOAST_LINES) {
            text = text.substr(0, end) + "\u2026";
            break;
        }
    }
    control->runWhenWindowIsShown(bind([this, text]() {
        MainWindow* win = control->getWindow();
        if (!win) {
            return;
        }
        if (toast && !g_object_get_data(G_OBJECT(toast.get()), "xoj-dismissed")) {
            toast.setText(text);
            return;
        }
        toast = xoj::gui::showLongToast(win->getToastOverlay(), text, TOAST_SECONDS);
        if (!toast) {
            return;
        }
        g_signal_connect(toast.get(), "dismissed", G_CALLBACK(+[](AdwToast* self, gpointer) {
                             g_object_set_data(G_OBJECT(self), "xoj-dismissed", GINT_TO_POINTER(1));
                         }),
                         nullptr);
    }));
}

void Plugin::stopBackgroundWork() {
    stoppedBackgroundWork = true;
    cancelJob();
    collectorSource.cancel();
    timers.clear();
    processes.clear();
    pictureAnswers.clear();
}

class Plugin::Running {
public:
    Running(Plugin& plugin, bool userAsked):
            plugin(plugin),
            origin(plugin.control->getEvents(), plugin.id),
            callScope(plugin.control, plugin, userAsked) {
        plugin.clock.enter();
    }
    ~Running() {
        plugin.clock.leave();
        if (!plugin.clock.isRunning() && plugin.host) {
            plugin.host->scriptReturned(plugin);
        }
    }
    Running(const Running&) = delete;
    Running& operator=(const Running&) = delete;

private:
    Plugin& plugin;
    const xoj::events::AppEvents::Origin origin;  ///< What the script changes is its own
    const xoj::plugin::PluginCallScope callScope;
};

bool Plugin::startJob(PluginJob request) {
    if (!lua || !valid || closing || unloading || stoppedBackgroundWork || job) {
        return false;
    }
    xoj::plugin::ScriptJob::Host jobHost;
    jobHost.schedule = [this]() { scheduleJob(); };
    jobHost.run = [this, readOnly = request.readOnly](const std::function<void()>& slice) {
        const Running running(*this, false);
        const bool before = std::exchange(this->readOnly, this->readOnly || readOnly);
        slice();
        this->readOnly = before;
    };
    jobHost.over = [this, before = memory.getUsed(), done = std::move(request.done)](xoj::plugin::ScriptJob::End end,
                                                                                     const std::string& error) {
        using End = xoj::plugin::ScriptJob::End;
        const std::string message = end == End::TOO_LONG        ? describeTimeLimit() :
                                    end == End::TOO_MUCH_MEMORY ? _("The plugin needs more than 1 GiB of memory") :
                                                                  error;
        jobSource.cancel();
        job.reset();  // This function is held by its caller. A new one may be started now
        if (std::exchange(jobHolds, false)) {
            control->getCommands().setGroupBlocked(id, false);
        }
        if (memory.getUsed() > before + MAX_JOB_GARBAGE) {
            collector.begin();
            scheduleCollection();
        }
        // Nothing of these runs the script here
        for (const auto& waiting: std::exchange(afterJob, {})) {
            waiting();
        }
        if (done) {
            done(end, message);
        }
    };
    const auto push = [run = std::move(request.run), arguments = std::move(request.arguments)](lua_State* L) {
        run->push(L);
        return arguments ? arguments(L) : 0;
    };
    job = std::make_unique<xoj::plugin::ScriptJob>(lua.get(), clock, memory, request.limits, push, std::move(jobHost));
    jobHolds = request.holdsPlugin;
    if (jobHolds) {
        control->getCommands().setGroupBlocked(id, true);
    }
    return true;
}

void Plugin::cancelJob() {
    if (job) {
        job->cancel();
    }
}

void Plugin::failJob(std::string message) {
    if (job) {
        job->fail(std::move(message));
    }
}

void Plugin::scheduleJob() {
    callWhenIdle(jobSource, [this]() { stepJob(); });
}

void Plugin::stepJob() {
    if (clock.isRunning()) {
        // A function of the script waits in a main loop of its own
        callAfter(jobSource, BUSY_POLL_MS, [this]() { stepJob(); });
    } else if (job) {
        job->step();
    }
}

void Plugin::scheduleCollection() {
    callWhenIdle(collectorSource, [this]() { stepCollection(); });
}

void Plugin::stepCollection() {
    if (!lua) {
        return;
    }
    if (clock.isRunning()) {
        callAfter(collectorSource, BUSY_POLL_MS, [this]() { stepCollection(); });
        return;
    }
    bool more = false;
    {
        // It calls functions of the script
        const Running running(*this, false);
        const bool before = std::exchange(readOnly, true);
        more = collector.step(lua.get(), clock, xoj::plugin::ScriptJob::Limits{}.slice);
        readOnly = before;
    }
    if (more) {
        scheduleCollection();
    }
}

std::string Plugin::describeTimeLimit() const {
    if (clock.getLimit() < std::chrono::seconds(1)) {
        return FS(_F("The script was stopped: it ran for more than {1} ms") %
                  static_cast<int>(std::chrono::ceil<std::chrono::milliseconds>(clock.getLimit()).count()));
    }
    return FS(_F("The script was stopped: it ran for more than {1} seconds") %
              static_cast<int>(std::chrono::ceil<std::chrono::seconds>(clock.getLimit()).count()));
}

bool Plugin::runProtected(int nargs, bool report, bool userAsked, std::string* error) {
    lua_State* L = lua.get();
    bool ok = false;
    bool stopped = false;
    const bool wasEnding = job && job->isEnding();
    std::string message;
    {
        const Running running(*this, userAsked);
        ok = lua_pcall(L, nargs, 0, 0) == LUA_OK;
        stopped = clock.isExpired();
        if (stopped) {
            // Such a script must not run again for the text of its error
            message = describeTimeLimit();
        } else if (!ok) {
            message = xoj::plugin::errorMessage(L);
        }
        if (!ok) {
            lua_pop(L, 1);
        }
    }

    if (ok && !stopped) {
        return true;
    }
    if (loading || inInitUi) {
        loadProblem = message;
    }
    if (error) {
        *error = message;
    } else if (report && (wasEnding || !job || !job->isEnding())) {
        // Not if it has ended the job, see ScriptJob::fail(): the end of the job tells that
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
