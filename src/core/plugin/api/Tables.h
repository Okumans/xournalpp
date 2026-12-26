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

extern "C" {
#include <lauxlib.h>  // for luaL_Reg
#include <lua.h>      // for lua_State
}

class Control;
namespace xoj::events {
struct ChangeSet;
enum class Event : size_t;
}  // namespace xoj::events

/// The functions of `app`: one table for each file. Each ends with {nullptr, nullptr}
namespace xoj::plugin::api {
extern const luaL_Reg actionsFunctions[];
extern const luaL_Reg dialogsFunctions[];
extern const luaL_Reg elementsFunctions[];
extern const luaL_Reg filesFunctions[];
extern const luaL_Reg fontsFunctions[];
extern const luaL_Reg pagesFunctions[];
extern const luaL_Reg uiFunctions[];
extern const luaL_Reg viewFunctions[];

/// The module xoj.plugin
extern const luaL_Reg pluginFunctions[];
/// The module xoj.commands
extern const luaL_Reg commandsFunctions[];
/// What can be called on a command, and the name of its metatable
extern const luaL_Reg commandMethods[];
constexpr const char* COMMAND_METATABLE = "xoj.Command";
/// The module xoj.events
extern const luaL_Reg eventsFunctions[];
/// What can be called on a subscription, and the name of its metatable
extern const luaL_Reg subscriptionMethods[];
constexpr const char* SUBSCRIPTION_METATABLE = "xoj.Subscription";
/// The function xoj.timer
extern const luaL_Reg timerFunctions[];
/// What can be called on a timer, and the name of its metatable
extern const luaL_Reg timerMethods[];
constexpr const char* TIMER_METATABLE = "xoj.Timer";
/// The module xoj.process
extern const luaL_Reg processFunctions[];
/// What can be called on a process, and the name of its metatable
extern const luaL_Reg processMethods[];
constexpr const char* PROCESS_METATABLE = "xoj.Process";
/// The function xoj.toast
extern const luaL_Reg toastFunctions[];
/// Pushes the handle of the timer
void pushTimer(lua_State* L, int id);
/// Pushes the table which onDone of a process gets
void pushProcessResult(lua_State* L, const BackgroundProcess::Result& result);
/// The module xoj.settings
extern const luaL_Reg settingsFunctions[];
/**
 * Pushes the table which a function subscribed to this event gets.
 * @param plugin the id of the plugin which subscribed
 * @return false, and nothing is pushed, if there is nothing to tell
 */
bool pushChange(lua_State* L, Control* control, xoj::events::Event event, const xoj::events::ChangeSet& set,
                const std::string& plugin);
}  // namespace xoj::plugin::api
