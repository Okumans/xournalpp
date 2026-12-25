/*
 * Xournal++
 *
 * No C function of the Lua library may be called without the guard against C++ exceptions
 *
 * @license GNU GPLv2 or later
 */

#include <string>
#include <vector>

#include <config-features.h>
#include <gtest/gtest.h>

#ifdef ENABLE_PLUGINS

#include "plugin/api/Common.h"
#include "plugin/luapi_application.h"

namespace {

/// Adds the names of the functions in the table on top of the stack, and in its tables, which are not guarded
void unguardedFunctions(lua_State* L, const std::string& prefix, std::vector<std::string>& found, size_t& count) {
    lua_pushnil(L);
    while (lua_next(L, -2) != 0) {
        const std::string name = prefix + "." + (lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "?");
        if (lua_isfunction(L, -1)) {
            ++count;
            if (lua_tocfunction(L, -1) != &applib_guarded) {
                found.push_back(name);
            }
        } else if (lua_istable(L, -1)) {
            unguardedFunctions(L, name, found, count);
        }
        lua_pop(L, 1);
    }
}

TEST(LuaApiGuardTest, everyFunctionOfTheLibraryIsGuarded) {
    lua_State* L = luaL_newstate();
    std::vector<std::string> found;
    size_t count = 0;
    for (const luaL_Reg& library: {luaL_Reg{"app", luaopen_app}, luaL_Reg{"xoj", luaopen_xoj}}) {
        luaL_requiref(L, library.name, library.func, 0);
        unguardedFunctions(L, library.name, found, count);
        lua_pop(L, 1);
    }
    EXPECT_EQ(found, std::vector<std::string>{});
    EXPECT_GE(count, 58u);  // the 49 functions and the 9 which only say that they do not exist
    lua_close(L);
}

}  // namespace

#endif
