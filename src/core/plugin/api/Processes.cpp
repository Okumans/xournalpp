/*
 * Xournal++
 *
 * Lua API, module xoj.process: programs which run beside the application
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <algorithm>    // for find
#include <array>        // for array
#include <cstring>      // for strlen
#include <memory>       // for make_shared
#include <string>       // for string
#include <string_view>  // for string_view
#include <utility>      // for move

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

constexpr std::array OPTIONS = {"argv", "cwd", "input", "onDone", "onLine", "onOutput", "onErrorLine"};

/// A Lua error for an option of the table at index 1 which does not exist: a typing mistake would never be found
void checkOptionNames(lua_State* L) {
    lua_pushnil(L);
    while (lua_next(L, 1)) {
        lua_pop(L, 1);
        if (lua_type(L, -1) != LUA_TSTRING) {
            luaL_error(L, "The options of xoj.process.run have names");
        }
        const std::string_view name = lua_tostring(L, -1);
        if (std::find(OPTIONS.begin(), OPTIONS.end(), name) == OPTIONS.end()) {
            luaL_error(L, "\"%s\" is not an option of xoj.process.run", name.data());
        }
    }
}

/// Where the function of this option is on the stack, 0 if there is none. A Lua error if it is something else
int functionOption(lua_State* L, const char* key) {
    const int type = lua_getfield(L, 1, key);
    if (type == LUA_TNIL) {
        return 0;
    }
    if (type != LUA_TFUNCTION) {
        luaL_error(L, "\"%s\" must be a function", key);
    }
    return lua_gettop(L);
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
    if (result.out) {
        setText(L, "stdout", *result.out);
    }
    if (result.err) {
        setText(L, "stderr", *result.err);
    }
    setBoolean(L, "stopped", result.stopped);
    setBoolean(L, "stdoutTruncated", result.outTruncated);
    setBoolean(L, "stderrTruncated", result.errTruncated);
}

/**
 * Starts a program and lets it run beside the application. No shell is involved: every entry of `argv` reaches the
 * program as it is. The program is looked for as a shell would, in PATH. It is killed, and everything it started with
 * it, when the plugin ends (switched off, loaded again, the application closed), so one which onUnload() starts does
 * not get far. A plugin can run 8 programs at once.
 *
 * @param opts {argv:string[], input:string, cwd:string, onDone:function, onLine:function, onOutput:function,
 *   onErrorLine:function}
 *   only `argv` is needed. An option which does not exist is an error
 *  - argv: the program and its arguments
 *  - input: written to the program's input, which is closed then. Without it the input is empty. A program which does
 *    not read it is no problem
 *  - cwd: the working folder. A relative one is in the folder of the plugin, which is the default
 *  - onLine: function(line, cut), called for each line of the output as soon as it is complete, without its end (\n,
 *    \r\n or \r). What is left at the end without one is a line too. A line of more than 4 MiB gives its first 4 MiB,
 *    without a character of UTF-8 which would be cut in two, and cut = true; the rest up to its end is thrown away
 *  - onOutput: function(text), called with the output in pieces of at most 64 KiB as it arrives, also without line
 *    ends. No piece ends inside of a character of UTF-8, and all pieces together are the output, byte for byte. Not
 *    together with onLine
 *  - onErrorLine: as onLine, for the error output
 *  - onDone: called once when the program has ended, after all output, with {code:integer|nil, signal:integer|nil,
 *    stdout:string|nil, stderr:string|nil, stdoutTruncated:boolean, stderrTruncated:boolean, stopped:boolean}:
 *    `code` is the exit code, `signal` what ended it otherwise. `stopped` is true if process:stop() was called before
 *    onDone came (or the program was stopped for its failures): output may then be missing. `stdout` is nil if onLine
 *    or onOutput got it, `stderr` if onErrorLine got it. What is not listened to is collected: the first 4 MiB of each,
 *    the rest is thrown away and the flag is set. The bytes are as the program wrote them, not checked to be UTF-8
 *
 * onDone comes when the program has ended and everything which holds its output, such as what it started, has closed
 * it. What still holds it after the program has ended is waited for one second, counted only while the output is read:
 * if it writes faster than the script reads, onDone may never come by itself. process:stop() ends this at any time.
 * @return Process
 *
 * The functions are called one after the other, in turns, so that the window goes on. While they are behind, the
 * program waits at its next write: nothing is lost, and nothing grows. Each call has 200 ms. After three failures in
 * a row the program is stopped, as with process:stop().
 *
 * Most programs keep their output back in blocks while nobody sits at a terminal. If nothing arrives, tell the program
 * to write at once: `python3 -u`, `flush=True`, `stdbuf -oL`, an option of the program.
 *
 * A program which cannot be started (there is none of this name, the folder does not exist) is a Lua error.
 *
 * Example:
 * local process = xoj.process.run{ argv = { "ping", "-c", "3", "example.org" },
 *                                  onLine = function(line) xoj.toast(line) end }
 */
static int applib_processRun(lua_State* L) {
    lua_settop(L, 1);
    luaL_checktype(L, 1, LUA_TTABLE);
    Plugin* plugin = Plugin::getPluginFromLua(L);

    // A Lua error skips destructors: everything is checked before there are objects
    checkOptionNames(L);
    const int argv = checkArgv(L);
    size_t inputLength = 0;
    const char* input = textOption(L, "input", &inputLength);
    size_t folderLength = 0;
    const char* folder = textOption(L, "cwd", &folderLength);
    const int onDone = functionOption(L, "onDone");
    const int onLine = functionOption(L, "onLine");
    const int onOutput = functionOption(L, "onOutput");
    const int onErrorLine = functionOption(L, "onErrorLine");
    if (onLine && onOutput) {
        return luaL_error(L, "\"onLine\" and \"onOutput\" cannot both be given");
    }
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
        auto held = [&](int index) -> std::shared_ptr<const LuaFunction> {
            if (!index) {
                return nullptr;
            }
            lua_pushvalue(L, index);
            return std::make_shared<LuaFunction>(*plugin, L);  // takes it off the stack
        };
        xoj::plugin::ScriptProcess::Functions functions{held(onDone), held(onLine), held(onOutput), held(onErrorLine)};
        std::string error;
        id = plugin->startProcess(request, std::move(functions), error);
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

/// The number of the process, whose table is the first argument
static int checkProcess(lua_State* L, const char* method) {
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_getfield(L, 1, "id");
    int isInteger = 0;
    const lua_Integer id = lua_tointegerx(L, -1, &isInteger);
    if (!isInteger) {
        return luaL_error(L, "This is not a process: call it with a colon, as in process:%s()", method);
    }
    return static_cast<int>(id);
}

/**
 * Asks the program and everything it started to end, and kills after 2 seconds what is left (Windows has no way to
 * ask: only the input is closed). What they still write is thrown away, and no more lines are handed on. `onDone` is
 * called, with `stopped = true`, once nothing of them is left and nothing holds the output; also for a program which
 * has ended by then. Calling it again, or after onDone, does nothing.
 *
 * Example: process:stop()
 */
static int applib_processStop(lua_State* L) {
    const int id = checkProcess(L, "stop");
    Plugin::getPluginFromLua(L)->stopProcess(id);
    return 0;
}

/**
 * Kills the program and everything it started. `onDone` is not called after this. Calling it again, or after the
 * program has ended, does nothing.
 *
 * Example: process:cancel()
 */
static int applib_processCancel(lua_State* L) {
    const int id = checkProcess(L, "cancel");
    Plugin::getPluginFromLua(L)->cancelProcess(id);
    return 0;
}

const xoj::plugin::api::ApiReg xoj::plugin::api::processFunctions[] = {
        {"run", applib_processRun, xoj::plugin::Permission::PROCESSES, xoj::plugin::api::NOT_DRAWING},
        {nullptr, nullptr}};

const xoj::plugin::api::ApiReg xoj::plugin::api::processMethods[] = {
        {"cancel", applib_processCancel}, {"stop", applib_processStop}, {nullptr, nullptr}};

#endif
