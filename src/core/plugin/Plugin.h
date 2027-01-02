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

#include <algorithm>  // for any_of, find_if
#include <atomic>     // for atomic
#include <cstddef>    // for size_t
#include <deque>      // for deque
#include <functional>
#include <map>       // for map
#include <memory>    // for unique_ptr, shared_ptr
#include <optional>  // for optional
#include <set>       // for set
#include <unordered_map>
#include <variant>  // for variant
#include <vector>   // for vector

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <string>       // for string
#include <string_view>  // for string_view
#include <utility>      // for move

#include <gtk/gtk.h>  // for GtkWindow

#include "control/events/ChangeSet.h"  // for ChangeSet
#include "gui/Toast.h"              // for Toast
#include "gui/form/Form.h"          // for FormField
#include "model/Font.h"             // for XojFont
#include "util/Json.h"              // for Object
#include "util/Registration.h"      // for Registration
#include "util/raii/AliveFlag.h"    // for AliveFlag
#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr
#include "util/raii/GSourceURef.h"  // for GSourceURef

#include "PluginPermissions.h"  // for Permission, PermissionSet
#include "ScriptClock.h"
#include "ScriptCollector.h"  // for ScriptCollector
#include "ScriptJob.h"        // for ScriptJob
#include "ScriptMemory.h"     // for ScriptMemory
#include "ScriptProcess.h"    // for ScriptProcess
#include "filesystem.h"       // for path

extern "C" {
#include <lua.h>  // for lua_State, lua_close
}

class Plugin;
class Control;
namespace xoj::events {
enum class Event : size_t;
}  // namespace xoj::events
namespace xoj::plugin {
class DocumentWindow;
class ScriptDocument;
class ScriptDocuments;
class ScriptPanel;
class ToolScript;
struct PanelDefinition;
struct ToolDefinition;
}  // namespace xoj::plugin
struct CommandSpec;
struct CommandPlace;

/// What a callback of a plugin gets: nothing, a mode or button, a file path, whether a switch is on, or the values of a
/// form
using PluginArgument = std::variant<std::monostate, ptrdiff_t, std::string, bool, xoj::json::Object>;

/**
 * A function of a script, kept until this is destroyed or the plugin is unloaded, whichever comes first: a callback
 * which waits in the main loop holds it for longer than the plugin is there
 */
class LuaFunction final {
public:
    /// Takes the function from the top of the stack of `L`, which may be a coroutine of the plugin
    LuaFunction(const Plugin& plugin, lua_State* L);
    ~LuaFunction();
    LuaFunction(const LuaFunction&) = delete;
    LuaFunction& operator=(const LuaFunction&) = delete;

    void push(lua_State* L) const;

private:
    std::weak_ptr<lua_State> main;
    int reference;
};

/// What a script gives as a callback: the name of a global function, or a function
using PluginCallback = std::variant<std::string, std::shared_ptr<const LuaFunction>>;

/// Why Lua is run, which decides what happens while the plugin is held, see Plugin::isHeld()
enum class PluginCall {
    COMMAND,          ///< A menu entry, toolbar button or key: not run while held
    ANSWER,           ///< The answer of a dialog opened by a user action: run when that ends
    CALLBACK_ANSWER,  ///< The answer of a dialog opened by a callback nobody clicked for
    SETUP,            ///< While the application starts: initUi()
    GESTURE,          ///< A function of a tool of the plugin: the user has pressed on the page
    CHECK,            ///< The `check` of a field
    DRAW,             ///< The `draw` of a drawing area, before a frame
};

/// A call with arguments of its own, whose result is read
struct ScriptCall {
    PluginCall kind = PluginCall::GESTURE;
    /// Pushes the arguments and returns how many
    std::function<int(lua_State*)> arguments{};
    /// Gets the first value which the function returned, on top of the stack. Runs as part of the call: it may throw
    std::function<void(lua_State*)> result{};
    /// The most this call may run, if that is less than the plugin may otherwise
    std::optional<ScriptClock::Clock::duration> limit{};
    /// The function may read and draw, and change nothing
    bool readOnly = false;
    /// How many values `result` gets, on top of the stack
    int results = 1;
    /// If set, gets the message of a failure, which is not shown
    std::string* error = nullptr;
};

/// A function of the script which works for a long time in slices, see ScriptJob. Nobody waits for it
struct PluginJob {
    std::shared_ptr<const LuaFunction> run;
    /// Pushes the arguments and returns how many
    std::function<int(lua_State*)> arguments{};
    /// The open document cannot be changed
    bool readOnly = true;
    /// See Plugin::isHeld(): nothing else of the plugin runs until the job is over, and its commands are grey. For a
    /// job during which the application is not blocked, as an export
    bool holdsPlugin = false;
    /// Called once, however it ends, also when the plugin is unloaded or the program is closed. `message`: a sentence
    /// for the user, if it has failed. Not called if the plugin is destroyed without that: only what it holds is let go
    std::function<void(xoj::plugin::ScriptJob::End, const std::string& message)> done{};
    xoj::plugin::ScriptJob::Limits limits{};
};

/// What a script can ask for itself. It is done once the call has returned
enum class PluginRequest { RELOAD, SWITCH_OFF };

/// Settings of a plugin which the user finds in the preferences
struct PluginFieldGroup {
    int number = 0;     ///< For Plugin::removeFields()
    std::string title;  ///< May be empty
    std::string description;
    std::vector<xoj::form::FormField> fields;  ///< Their ids are the names of the settings
    bool inPreferences = true;                 ///< Otherwise they are options of a tool and nothing else

    /// The field of this id, or nullptr
    const xoj::form::FormField* find(std::string_view id) const {
        const auto it =
                std::find_if(fields.begin(), fields.end(), [id](const auto& f) { return f.field->getId() == id; });
        return it == fields.end() ? nullptr : &*it;
    }
};

/// Who switches the plugin on and off
class PluginHost {
public:
    virtual void requestFromScript(Plugin& plugin, PluginRequest request) = 0;
    /// The last call into the script has returned
    virtual void scriptReturned(Plugin& plugin) = 0;
    /// The group is about to go: its functions can still be called
    virtual void fieldsLeave(Plugin& plugin, const PluginFieldGroup& group) = 0;
    /// There is a group more or less
    virtual void fieldsChanged(Plugin& plugin) = 0;

protected:
    ~PluginHost() = default;
};

class Plugin final {
public:
    /// How many programs a plugin may run at once
    static constexpr size_t MAX_PROCESSES = 8;

    /// @param name the name of the folder
    Plugin(Control* control, std::string name, fs::path path);
    ~Plugin();

    /// See AliveToken::bind(): for callbacks which may come back after the plugin is gone
    template <class Fn>
    [[nodiscard]] auto bind(Fn fn) const {
        return this->aliveFlag.bind(std::move(fn));
    }

    /// The pixels of the pictures which the plugin holds, see xoj.image
    const std::shared_ptr<std::atomic<size_t>>& getPictureAllowance() const { return pictureAllowance; }
    /// Calls `run` with whether the picture can be read, from the main loop, once
    void tellPicture(std::shared_ptr<const LuaFunction> run, bool readable);

    /// Adds a text which a toolbar layout can place. Nothing if the id is taken
    void registerPlaceholder(const std::string& id, const std::string& description);
    /// @return false if this plugin has no text of this id
    bool setPlaceholderValue(const std::string& id, const std::string& value);

    /// What makes it the same plugin in another folder: "id=" of plugin.ini, else the name of the folder
    const std::string& getId() const { return id; }
    /// For a plugin whose id another one of the same kind of folder has
    void setId(std::string newId) { id = std::move(newId); }
    /// For a plugin which cannot be run at all: getLoadProblem() tells why
    void refuse(std::string why) { loadProblem = std::move(why); }

    /// Where its commands are among those of the other plugins, see CommandSpec::place
    void setRank(size_t newRank) { rank = newRank; }
    void setHost(PluginHost* newHost) { host = newHost; }

    /// Whether a function of the script runs at this moment. Then it cannot be unloaded
    bool isRunning() const { return clock.isRunning(); }
    ScriptClock& getClock() { return clock; }
    /// Whether loadScript() tried to run the script, whether it worked or not
    bool isStarted() const { return started; }
    /// Whether the script is being loaded, or its initUi() runs
    bool isStarting() const { return loading || inInitUi; }

    /**
     * Calls onUnload(), takes back all the plugin added and closes its dialogs. The script is gone then, unless it has
     * windows of its own (see hasOwnWindows()), which still need it.
     * @return false, and nothing happens, while a function of the script runs
     */
    bool unload();

    /// Whether the script loaded a library (LuaGObject) with which it can make windows that only it knows of
    bool hasOwnWindows() const;

    /// Closes this window when the plugin is unloaded
    void closeWithPlugin(GtkWindow* window);

    void request(PluginRequest request) {
        if (host) {
            host->requestFromScript(*this, request);
        }
    }

public:
    /// Load the plugin script
    void loadScript();

    /// Check if this plugin is valid
    auto isValid() const -> bool;

    /// Register toolbar item and all other UI stuff
    void registerToolbar();

    /// @return the Plugin name
    auto getName() const -> std::string const&;

    /// @return why the plugin cannot be loaded or failed while it was loaded, or an empty string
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

    /// @return the number of the handler, for removeEventHandler(), or 0 while the plugin is closing
    int addEventHandler(xoj::events::Event event, std::shared_ptr<const LuaFunction> run);
    /// Does nothing for a handler which is not there
    void removeEventHandler(int handler) { eventHandlers.erase(handler); }

    /// @return the number of the timer, for removeTimer(), or 0 while the plugin is closing
    int addTimer(unsigned intervalMs, std::shared_ptr<const LuaFunction> run);
    /// Does nothing for a timer which is not there
    void removeTimer(int timer) { timers.erase(timer); }

    /// How many tools a plugin may have at once
    static constexpr size_t MAX_TOOLS = 16;
    /// @param ownOptions those which are no settings yet. @return why the tool cannot be added, or an empty text
    std::string addTool(xoj::plugin::ToolDefinition definition, std::vector<xoj::form::FormField> ownOptions);
    /// Does nothing for a tool which is not there
    void removeTool(const std::string& id);
    bool hasTool(const std::string& id) const;
    /// @return false if there is no such tool
    bool selectTool(const std::string& id);

    static constexpr size_t MAX_PANELS = 4;
    /// @return why the panel cannot be added, or an empty text
    std::string addPanel(xoj::plugin::PanelDefinition definition);
    /// Does nothing for a panel which is not there
    void removePanel(const std::string& id);
    /// nullptr if there is none
    std::shared_ptr<xoj::plugin::ScriptPanel> findPanel(const std::string& id) const;
    /// Whether showing a panel moves the keyboard into it: always, or only if it was not on screen
    enum class Keyboard { TAKE, IF_NEW };
    void showPanel(const std::string& id, Keyboard keyboard);

    static constexpr size_t MAX_FIELD_GROUPS = 16;
    /// Gives the group its number. @return why it cannot be added, or an empty text
    std::string addFields(PluginFieldGroup& group);
    /// Does nothing for a group which is not there
    void removeFields(int number);
    const std::vector<std::shared_ptr<const PluginFieldGroup>>& getFieldGroups() const { return fieldGroups; }
    /// Whether the user finds settings of it in the preferences
    bool hasPreferences() const {
        return std::any_of(fieldGroups.begin(), fieldGroups.end(), [](const auto& g) { return g->inPreferences; });
    }
    /// The field for this setting, or nullptr
    const xoj::form::Field* findField(std::string_view name) const;
    /// The group it is in, or nullptr
    std::shared_ptr<const PluginFieldGroup> findGroupOf(std::string_view name) const;

    /// What xoj.settings.get() gives for it
    xoj::json::Value getFieldValue(const xoj::form::Field& field) const;
    /// Why the user cannot choose this value, or an empty text. Asks `check` of the script
    std::string findRefusal(const PluginFieldGroup& group, const xoj::form::Field& field,
                            const xoj::json::Value& value) const;
    /**
     * Keeps what the user chose. The default is not stored: another one later applies to who did not choose otherwise.
     * @param picked if the user picked a file for it now: only then xoj.image may read it
     * @return why it cannot be stored, or an empty text
     */
    std::string storeFieldValue(const xoj::form::Field& field, const xoj::json::Value& value,
                                const xoj::form::PickedFile* picked) const;
    /// The sentence for the user
    std::string describeRefusal(const xoj::form::Field& field, const std::string& refusal) const;

    /// The user picked this file for the plugin in a dialog: until it is unloaded
    void allowPicture(xoj::form::PickedFile file);
    /**
     * The file behind `path` if xoj.image may read it because the user picked it, in a dialog or for a setting, and it
     * is still the same one. No other way to read or write gets to know of it
     */
    std::optional<fs::path> findPickedPicture(const std::string& path) const;

    bool isAtProcessLimit() const { return processes.size() >= MAX_PROCESSES; }
    /**
     * @return the number of the process, for cancelProcess(). 0, with the reason in `error`, if it cannot be started,
     * or without one while the plugin is closing
     */
    int startProcess(const BackgroundProcess::Request& request, xoj::plugin::ScriptProcess::Functions functions,
                     std::string& error);
    /**
     * The one place which decides what this plugin may start: makes the request one under programs= of plugin.ini, if
     * it has that line. xoj.process.run asks it, and so must everything else which starts a program for a plugin
     * @return what is wrong, nothing if it may be started
     */
    std::optional<std::string> checkProgram(BackgroundProcess::Request& request) const;
    /// What the plugin manager shows of a program which runs
    struct RunningProgram {
        int id;
        std::string name;  ///< Of the file, without the arguments
        gint64 since;      ///< g_get_monotonic_time()
        bool stopping;     ///< Asked to end already
    };
    std::vector<RunningProgram> getRunningPrograms() const;
    /// Kills it. Does nothing for a process which is not there
    void cancelProcess(int process) { processes.erase(process); }
    /// CLOSED for a process which is over or was cancelled
    BackgroundProcess::Written writeProcess(int process, std::string bytes) {
        const auto it = processes.find(process);
        return it == processes.end() ? BackgroundProcess::Written::CLOSED : it->second->write(std::move(bytes));
    }
    void closeProcessInput(int process) {
        if (const auto it = processes.find(process); it != processes.end()) {
            it->second->closeInput();
        }
    }
    /// Asks it to end; its onDone is called. Does nothing for a process which is not there
    void stopProcess(int process) {
        if (const auto it = processes.find(process); it != processes.end()) {
            it->second->stop();
        }
    }

    /**
     * Starts a job. One at a time. Between its slices no timer, no function for a program or a picture and no check of
     * a value runs. But events, commands, functions of tools and panels, answers of dialogs and signals of its own
     * windows do, and may change what the job works with. Only whoever starts it can keep them away, except for the
     * signals: with PluginJob::holdsPlugin, or by blocking the application until it is done.
     * @return false if one is there, or the plugin is not running
     */
    bool startJob(PluginJob job);
    /// Does nothing if there is none. If a slice runs, it ends the job
    void cancelJob();
    /// Ends it as FAILED, soon and not at once, so also while the script runs. `message`: a sentence for the user
    void failJob(std::string message);
    bool hasJob() const { return job != nullptr; }
    /// Whether what the user asks the script for has to wait or is refused: the application is blocked, or the plugin
    /// has a job which wants to be alone with the script. Other plugins do not notice the second
    bool isHeld() const;
    /// Runs `fn` when the plugin is not held any more, and not if it is gone by then. Only while isHeld()
    void runWhenNotHeld(std::function<void()> fn);

    /// Shows a short message of this plugin
    void showToast(std::string text);
    /// Ends the timers, programs and the job; none can be started after this
    void stopBackgroundWork();

    /// The image if `name` is a file in the folder of the plugin, else an empty string
    std::string findImage(const std::string& name) const;

    ///@return The main controller
    auto getControl() const -> Control*;

    /// What the plugin asked for in plugin.ini (or everything if permissions= is missing)
    const xoj::plugin::PermissionSet& getPermissions() const { return permissions; }
    bool hasPermission(xoj::plugin::Permission required) const { return permissions.has(required); }

private:
    /// Load ini file
    void loadIni();

    /// Sets `loadProblem` if "api=" of plugin.ini asks for something which is not there
    void checkApiVersion(const char* api);

    /// Load custom Lua Libraries
    static void registerXournalppLibs(lua_State* luaPtr);

public:
    /// Get Plugin from lua engine
    static auto getPluginFromLua(lua_State* lua) -> Plugin*;

    /**
     * The only way into the Lua code once the script is loaded. Ends the gestures which hold elements of the document,
     * limits the time and reports an error.
     * @return whether the function ran to its end without an error; false if it was refused or postponed
     */
    bool call(const PluginCallback& fnc, PluginArgument argument = {}, PluginCall kind = PluginCall::COMMAND);

    /**
     * The same way into Lua, for a function which gets and returns values.
     * @return whether it ran to its end without an error, and its result could be read
     */
    bool call(const PluginCallback& fnc, const ScriptCall& how);

    /**
     * For a function which the user has asked for, as a command, but which gets values. It has a time of its own: what
     * the user does while another function of the script waits does not end that one.
     * @param arguments pushes them and returns how many
     */
    bool callForUser(const PluginCallback& fnc, std::function<int(lua_State*)> arguments);

    /// Whether the running function may only read and draw
    bool isReadOnly() const { return readOnly; }
    /// Whether the `draw` of a drawing area runs: then only what a function registered for it does can be called
    bool isDrawing() const { return drawingCalls > 0; }
    /// The font of the area which is drawn, which a text without one has
    const std::optional<XojFont>& getDrawingFont() const { return drawingFont; }
    /// @return what was there
    std::optional<XojFont> setDrawingFont(std::optional<XojFont> font) {
        return std::exchange(drawingFont, std::move(font));
    }
    /// The bytes of the textures of all drawing areas of the plugin
    const std::shared_ptr<std::atomic<size_t>>& getTextureBytes() const { return textureBytes; }
    /// Whether a function which nobody asked for can be called now: no job, gesture or other call of the script
    bool isFreeForCallbacks() const;
    /// Whether this plugin is still enabled and able to run callbacks once busy work ends
    bool isAliveForCallbacks() const;
    /**
     * Calls `fn` when the job of the plugin has ended or the application is not blocked any more.
     * @return false if neither is what keeps the plugin from being called
     */
    bool callWhenFree(std::function<void()> fn);
    /// Whether a field is being checked: then nothing may change the panel, which would ask the check again
    bool isChecking() const { return checking; }

    /// Shows the message as an error of the plugin, also one which has been shown before
    void reportAgain(const std::string& message);

    /// What xoj.document works with, or nullptr
    xoj::plugin::ScriptDocument* getScriptDocument() const { return document.get(); }
    /// It and others, for what gives the script a document of its own for a while. nullptr without a document
    xoj::plugin::ScriptDocuments* getScriptDocuments() const { return documents.get(); }
    /// The state on which the script was started
    lua_State* getLuaState() const { return lua.get(); }
    /// Expired as soon as it is being closed
    std::weak_ptr<lua_State> getWeakLuaState() const { return lua; }

private:
    /// What is set for as long as the script runs
    class Running;
    /// Runs a slice of the job when the application has nothing else to do
    void scheduleJob();
    void stepJob();
    /// Collects what a job has left behind, when the application has nothing else to do
    void scheduleCollection();
    void stepCollection();
    /// The sentence for a script which ran for too long
    std::string describeTimeLimit() const;

    /// Gives the tool to the application. @return why it cannot be, or nullptr
    const char* registerTool(const std::string& id, std::shared_ptr<xoj::plugin::ToolScript> script);

    /// Before a command or an answer: nothing may hold elements of the document
    void prepareUserCall();
    /// Keeps the answer until the application is no longer blocked
    void postpone(const PluginCallback& fnc, PluginArgument argument, bool userAsked);
    void runPostponedCalls();
    bool invoke(const PluginCallback& fnc, const PluginArgument& argument, bool userAsked);
    void addToRegistry(CommandSpec spec, std::string id);
    /// Of what is added now
    CommandPlace currentPlace() const;
    /// Takes away the tools which removeTool() could not take away at once
    void sweepTools();
    /// Runs the function and the `nargs` arguments on top of the stack, with the time limit and the error report
    bool runProtected(int nargs, bool report = true, bool userAsked = false, std::string* error = nullptr);
    void pushFunction(const PluginCallback& fnc, int& nargs);
    void deliverEvent(int handler, xoj::events::Event event, const xoj::events::ChangeSet& set);
    void deliverHeldEvents();
    /// Runs `fn` from the main loop when that may be so again. `source` is what is waited with, if with any
    void retryWhenFree(xoj::util::GSourceURef& source, std::function<void()> fn);
    void fireTimer(int timer);
    void deliverPicture(int answer);
    /// runProtected() with the time which a callback has
    bool runCallback(int nargs, bool report);
    /**
     * Runs the function and arguments on top of the stack as the callback of the entry `id` of `handlers`, which has
     * `failures`. One which failed too often in a row is ended.
     */
    template <class Handlers>
    void runRepeatedCallback(Handlers& handlers, int id, int nargs, const char* what);
    /// Calls onUnload() with a short time limit
    void runOnUnload();
    /// Takes back all which the plugin added, and lets go of answers which are still expected
    void withdraw();
    /// Takes away all that the script has added, and stops what it has started
    void removeAdditions();
    void closeLua();
    void reportError(const std::string& message);

    xoj::util::AliveFlag aliveFlag;
    Control* control;  ///< The main controller
    /// What xoj.document works with. Before `lua`, which uses it until it is closed
    std::unique_ptr<xoj::plugin::DocumentWindow> documentWindow;
    std::unique_ptr<xoj::plugin::ScriptDocument> document;    ///< The one in the window
    std::unique_ptr<xoj::plugin::ScriptDocuments> documents;  ///< It, and those of a job
    ScriptClock clock;                                        ///< Before `lua`, which uses it until it is closed
    xoj::plugin::ScriptMemory memory;                         ///< Also before `lua`
    int drawingCalls = 0;                                     ///< See isDrawing()
    std::optional<XojFont> drawingFont;
    const std::shared_ptr<std::atomic<size_t>> textureBytes = std::make_shared<std::atomic<size_t>>(0);
    std::shared_ptr<lua_State> lua;  ///< Lua engine. Nobody else keeps it
    std::unique_ptr<xoj::plugin::ScriptJob> job;
    bool jobHolds = false;                        ///< PluginJob::holdsPlugin of it
    xoj::util::GSourceURef jobSource;             ///< Of its next slice
    std::vector<std::function<void()>> afterJob;  ///< See callWhenFree()
    xoj::plugin::ScriptCollector collector;
    xoj::util::GSourceURef collectorSource;
    struct PostponedCall {
        PluginCallback callback;
        PluginArgument argument;
        bool userAsked = false;
    };
    std::deque<PostponedCall> postponed;                          ///< Answers which wait, see isHeld()
    std::set<std::string> reportedErrors;                         ///< Each is shown once per action of the user
    std::map<std::string, xoj::util::Registration> commands;      ///< By their id
    size_t uiEntries = 0;                                         ///< See registerUi()
    std::map<std::string, xoj::util::Registration> placeholders;  ///< By their id in a layout
    struct EventHandler {
        std::shared_ptr<const LuaFunction> run;
        xoj::util::Registration subscription;
        int failures = 0;  ///< In a row
    };
    std::map<int, EventHandler> eventHandlers;  ///< By their number
    struct HeldEvent {
        xoj::events::Event event;
        xoj::events::ChangeSet set;
    };
    std::map<int, HeldEvent> heldEvents;  ///< For these handlers, when the plugin is not held any more
    int lastEventHandler = 0;
    struct Timer {
        std::shared_ptr<const LuaFunction> run;
        unsigned intervalMs = 0;
        int failures = 0;
        xoj::util::GSourceURef source;  ///< Of the next call
    };
    std::map<int, Timer> timers;  ///< By their number
    int lastTimer = 0;
    std::map<int, std::unique_ptr<xoj::plugin::ScriptProcess>> processes;  ///< By their number
    /// Unique in the application: a reload makes a new plugin, and the manager tells programs apart by their number
    static inline int lastProcess = 0;
    struct PictureAnswer {
        std::shared_ptr<const LuaFunction> run;
        bool readable = false;
        xoj::util::GSourceURef source;  ///< Of the call
    };
    std::map<int, PictureAnswer> pictureAnswers;  ///< Which wait to be told
    int lastPictureAnswer = 0;
    std::shared_ptr<std::atomic<size_t>> pictureAllowance = std::make_shared<std::atomic<size_t>>(0);
    std::vector<std::shared_ptr<const PluginFieldGroup>> fieldGroups;  ///< In the order in which they were added
    int lastFieldGroup = 0;
    std::vector<xoj::form::PickedFile> pickedInDialogs;
    xoj::gui::Toast toast;  ///< The last one of this plugin
    std::vector<std::unique_ptr<GWeakRef, void (*)(GWeakRef*)>> dialogs;
    PluginHost* host = nullptr;
    size_t rank = 0;
    std::string id;          ///< See getId()
    bool started = false;    ///< See isStarted()
    bool loading = false;    ///< The main file runs
    bool closing = false;    ///< Nothing can be added any more
    bool unloading = false;  ///< No job can be started any more
    bool stoppedBackgroundWork = false;
    bool readOnly = false;  ///< See isReadOnly()
    bool checking = false;  ///< See isChecking()
    int toolCalls = 0;      ///< Functions of tools which run: their tools stay until they have returned
    struct ScriptToolEntry {
        std::shared_ptr<xoj::plugin::ToolScript> script;
        xoj::util::Registration registration;  ///< Of the tool which knows the script weakly
    };
    std::map<std::string, ScriptToolEntry> tools;  ///< By their id
    struct PendingTool {
        std::shared_ptr<xoj::plugin::ToolScript> script;
        bool select = false;  ///< The script has chosen it already
    };
    /// Added under the id of a tool which was removed during a call of a tool: they wait until that one is gone
    std::map<std::string, PendingTool> replacements;
    xoj::util::GSourceURef toolSweep;
    struct PanelEntry {
        std::shared_ptr<xoj::plugin::ScriptPanel> panel;
        xoj::util::Registration tab;
    };
    std::map<std::string, PanelEntry> panels;  ///< By their id

    std::string name;         ///< Plugin name
    std::string description;  ///< Description of the plugin
    std::string author;       ///< Author of the plugin
    std::string version;      ///< Plugin version
    std::string mainfile;     ///< Main plugin script
    std::string loadProblem;  ///< Why the plugin cannot be loaded
    fs::path path;            ///< Plugin root path
    xoj::plugin::PermissionSet permissions = xoj::plugin::PermissionSet::unlisted();
    bool enabled = false;         ///< The plugin is enabled
    bool defaultEnabled = false;  ///< The plugin is default enabled
    bool inInitUi = false;        ///< Flag to check if init ui is currently running
    bool valid = false;           ///< Flag if the plugin is valid / correct loaded
};

#else
struct Plugin final {};  ///< empty struct, since Plugins are not available
#endif
