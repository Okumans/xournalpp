/*
 * Xournal++
 *
 * Lua API, module xoj.process: programs which run beside the application
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <cstring>  // for strlen
#include <memory>   // for make_shared
#include <string>   // for string
#include <utility>  // for move

#include "plugin/Plugin.h"                     // for Plugin
#include "plugin/process/BackgroundProcess.h"  // for BackgroundProcess
#include "util/PathUtil.h"                     // for fromGFilename

#include "Common.h"
#include "Tables.h"

namespace {

void setText(lua_State* L, const char* key, const std::string& text) {
    lua_pushlstring(L, text.data(), text.size());
    lua_setfield(L, -2, key);
}

void setBoolean(lua_State* L, const char* key, bool value) {
    lua_pushboolean(L, value);
    lua_setfield(L, -2, key);
}

/// A string of the options at index 1, which stays on the stack. nullptr if there is none
const char* textOption(lua_State* L, const char* key, size_t* length) {
    const int type = lua_getfield(L, 1, key);
    if (type != LUA_TNIL && type != LUA_TSTRING) {
        luaL_error(L, "\"%s\" must be a string", key);
    }
    return lua_tolstring(L, -1, length);
}

/// A Lua error unless "argv" of the options at index 1 is a list of strings; it stays on the stack
int checkArgv(lua_State* L) {
    if (lua_getfield(L, 1, "argv") != LUA_TTABLE || lua_rawlen(L, -1) == 0) {
        luaL_error(L, "A process needs \"argv\", a list of the program and its arguments");
    }
    const int argv = lua_gettop(L);
    const lua_Integer count = static_cast<lua_Integer>(lua_rawlen(L, argv));
    for (lua_Integer i = 1; i <= count; ++i) {
        size_t length = 0;
        const char* text = lua_rawgeti(L, argv, i) == LUA_TSTRING ? lua_tolstring(L, -1, &length) : nullptr;
        if (!text || std::strlen(text) != length) {
            luaL_error(L, "\"argv\" must be a list of strings without zero bytes");
        }
        lua_pop(L, 1);
    }
    return argv;
}

}  // namespace

void xoj::plugin::api::pushProcessResult(lua_State* L, const BackgroundProcess::Result& result) {
    lua_newtable(L);
    if (result.code) {
        lua_pushinteger(L, *result.code);
        lua_setfield(L, -2, "code");
    }
    if (result.signal) {
        lua_pushinteger(L, *result.signal);
        lua_setfield(L, -2, "signal");
    }
    setText(L, "stdout", result.out);
    setText(L, "stderr", result.err);
    setBoolean(L, "stdoutTruncated", result.outTruncated);
    setBoolean(L, "stderrTruncated", result.errTruncated);
}

/**
 * Starts a program and lets it run beside the application. No shell is involved: every entry of `argv` reaches the
 * program as it is. The program is looked for as a shell would, in PATH. It is killed, and everything it started with
 * it, when the plugin ends (switched off, loaded again, the application closed), so one which onUnload() starts does
 * not get far. A plugin can run 8 programs at once.
 *
 * @param opts {argv:string[], input:string, cwd:string, onDone:function}
 *   only `argv` is needed
 *  - argv: the program and its arguments
 *  - input: written to the program's input, which is closed then. Without it the input is empty. A program which does
 *    not read it is no problem
 *  - cwd: the working folder. A relative one is in the folder of the plugin, which is the default
 *  - onDone: called once when the program has ended, with {code:integer|nil, signal:integer|nil, stdout:string,
 *    stderr:string, stdoutTruncated:boolean, stderrTruncated:boolean}: `code` is the exit code, `signal` what
 *    ended it otherwise. The first 4 MiB of each output are kept, the rest is thrown away and the flag is set. The
 *    bytes are as the program wrote them, not checked to be UTF-8. If the program ends but something it started
 *    keeps its output open, this is called one second later. A call has 200 ms.
 * @return Process
 *
 * A program which cannot be started (there is none of this name, the folder does not exist) is a Lua error.
 *
 * Example:
 * local process = xoj.process.run{ argv = { "git", "status", "--short" }, cwd = "/home/me/notes",
 *                                  onDone = function(result) print(result.code, result.stdout) end }
 */
static int applib_processRun(lua_State* L) {
    lua_settop(L, 1);
    luaL_checktype(L, 1, LUA_TTABLE);
    Plugin* plugin = Plugin::getPluginFromLua(L);

    // A Lua error skips destructors: everything is checked before there are objects
    const int argv = checkArgv(L);
    size_t inputLength = 0;
    const char* input = textOption(L, "input", &inputLength);
    size_t folderLength = 0;
    const char* folder = textOption(L, "cwd", &folderLength);
    const int onDoneType = lua_getfield(L, 1, "onDone");
    if (onDoneType != LUA_TNIL && onDoneType != LUA_TFUNCTION) {
        return luaL_error(L, "\"onDone\" must be a function");
    }
    const int onDone = lua_gettop(L);
    if (plugin->isAtProcessLimit()) {
        return luaL_error(L, "Too many programs run at once: at most %d", static_cast<int>(Plugin::MAX_PROCESSES));
    }

    lua_newtable(L);  // the result
    luaL_setmetatable(L, xoj::plugin::api::PROCESS_METATABLE);
    int id = 0;
    bool failed = false;
    {
        BackgroundProcess::Request request;
        const lua_Integer count = static_cast<lua_Integer>(lua_rawlen(L, argv));
        for (lua_Integer i = 1; i <= count; ++i) {
            lua_rawgeti(L, argv, i);
            request.argv.emplace_back(lua_tostring(L, -1));
            lua_pop(L, 1);
        }
        if (input) {
            request.input.emplace(input, inputLength);
        }
        request.folder = plugin->getPath();
        if (folder) {
            request.folder /= Util::fromGFilename(folder);  // An absolute one replaces it
        }
        std::shared_ptr<const LuaFunction> done;
        if (onDoneType == LUA_TFUNCTION) {
            lua_pushvalue(L, onDone);
            done = std::make_shared<LuaFunction>(*plugin, L);  // takes it off the stack
        }
        std::string error;
        id = plugin->startProcess(request, std::move(done), error);
        if (!error.empty()) {
            failed = true;
            lua_pushfstring(L, "Could not start \"%s\": %s", request.argv.front().c_str(), error.c_str());
        }
    }
    if (failed) {
        return lua_error(L);
    }
    lua_pushinteger(L, id);
    lua_setfield(L, -2, "id");
    return 1;
}

/**
 * Kills the program and everything it started. `onDone` is not called after this. Calling it again, or after the
 * program has ended, does nothing.
 *
 * Example: process:cancel()
 */
static int applib_processCancel(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_getfield(L, 1, "id");
    int isInteger = 0;
    const lua_Integer id = lua_tointegerx(L, -1, &isInteger);
    if (!isInteger) {
        return luaL_error(L, "This is not a process: call it with a colon, as in process:cancel()");
    }
    Plugin::getPluginFromLua(L)->cancelProcess(static_cast<int>(id));
    return 0;
}

const xoj::plugin::api::ApiReg xoj::plugin::api::processFunctions[] = {
        {"run", applib_processRun, xoj::plugin::Permission::PROCESSES, xoj::plugin::api::NOT_DRAWING},
        {nullptr, nullptr}};

const xoj::plugin::api::ApiReg xoj::plugin::api::processMethods[] = {{"cancel", applib_processCancel},
                                                                     {nullptr, nullptr}};

#endif
