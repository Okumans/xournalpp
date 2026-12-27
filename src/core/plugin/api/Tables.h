/*
 * Xournal++
 *
 * Lua API, application library: the function tables
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <string>   // for string

#include "plugin/BackgroundProcess.h"  // for BackgroundProcess
#include "plugin/PluginPermissions.h"  // for Permission

extern "C" {
#include <lauxlib.h>  // for luaL_Reg
#include <lua.h>      // for lua_State, lua_CFunction
}

class Control;
namespace xoj::events {
struct ChangeSet;
enum class Event : size_t;
}  // namespace xoj::events

/// The functions of `app` and `xoj`: one table for each file, with the permission each needs. Ends with {nullptr,
/// nullptr}
namespace xoj::plugin::api {

struct ApiReg {
    const char* name;
    lua_CFunction func;
    Permission permission = Permission::NONE;
    /// Whether it can be called while a function given to xoj.document.edit() runs. Not what changes the document in
    /// another way, runs commands or opens and writes files
    enum class InEdit : bool { NO, YES } inEdit = InEdit::YES;
};
constexpr auto NOT_IN_EDIT = ApiReg::InEdit::NO;

extern const ApiReg actionsFunctions[];
extern const ApiReg dialogsFunctions[];
extern const ApiReg elementsFunctions[];
extern const ApiReg filesFunctions[];
extern const ApiReg fontsFunctions[];
extern const ApiReg pagesFunctions[];
extern const ApiReg uiFunctions[];
extern const ApiReg viewFunctions[];

/// The module xoj.plugin
extern const ApiReg pluginFunctions[];
/// The module xoj.commands
extern const ApiReg commandsFunctions[];
/// What can be called on a command, and the name of its metatable
extern const ApiReg commandMethods[];
constexpr const char* COMMAND_METATABLE = "xoj.Command";
/// The module xoj.events
extern const ApiReg eventsFunctions[];
/// What can be called on a subscription, and the name of its metatable
extern const ApiReg subscriptionMethods[];
constexpr const char* SUBSCRIPTION_METATABLE = "xoj.Subscription";
/// The function xoj.timer
extern const ApiReg timerFunctions[];
/// What can be called on a timer, and the name of its metatable
extern const ApiReg timerMethods[];
constexpr const char* TIMER_METATABLE = "xoj.Timer";
/// The module xoj.process
extern const ApiReg processFunctions[];
/// What can be called on a process, and the name of its metatable
extern const ApiReg processMethods[];
constexpr const char* PROCESS_METATABLE = "xoj.Process";
/// The function xoj.toast
extern const ApiReg toastFunctions[];
/// Pushes the handle of the timer
void pushTimer(lua_State* L, int id);
/// Pushes the table which onDone of a process gets
void pushProcessResult(lua_State* L, const BackgroundProcess::Result& result);
/// The module xoj.document
extern const ApiReg documentFunctions[];
/// What can be called on a page, a layer and an element
extern const ApiReg pageMethods[];
extern const ApiReg layerMethods[];
extern const ApiReg elementMethods[];
/// Makes the metatables of the three, and pushes the constant MIXED
void openDocumentHandles(lua_State* L);
/// Gives the table on top of the stack, xoj.document, the fields which are no functions
void openDocumentFields(lua_State* L);
/// The module xoj.settings
extern const ApiReg settingsFunctions[];
/**
 * Pushes the table which a function subscribed to this event gets.
 * @param plugin the id of the plugin which subscribed
 * @return false, and nothing is pushed, if there is nothing to tell
 */
bool pushChange(lua_State* L, Control* control, xoj::events::Event event, const xoj::events::ChangeSet& set,
                const std::string& plugin);
}  // namespace xoj::plugin::api
