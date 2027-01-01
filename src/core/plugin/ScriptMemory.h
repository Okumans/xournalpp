/*
 * Xournal++
 *
 * How much memory the Lua state of a plugin has, and a limit for it
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <algorithm>  // for max
#include <cstddef>    // for size_t
#include <optional>   // for optional
#include <utility>    // for pair

extern "C" {
#include <lua.h>  // for lua_State, lua_Alloc
}

namespace xoj::plugin {

/**
 * Counts what Lua allocates. Whoever sets a limit asks isExceeded() again and again, and then ends the script where
 * that does no harm: a function of the application may be giving something to Lua, and an error there would skip its
 * destructors. So Lua itself gets half as much again before it is refused more, which is an error. It collects its
 * garbage then and asks once more.
 */
class ScriptMemory {
public:
    ScriptMemory() = default;
    ScriptMemory(const ScriptMemory&) = delete;
    ScriptMemory& operator=(const ScriptMemory&) = delete;

    /// To be called once. It has to live until the state is closed
    void install(lua_State* L) {
        allocator = lua_getallocf(L, &allocatorData);
        used = static_cast<size_t>(lua_gc(L, LUA_GCCOUNT, 0)) * 1024 + static_cast<size_t>(lua_gc(L, LUA_GCCOUNTB, 0));
        lua_setallocf(L, allocate, this);
    }

    void setLimit(size_t bytes) {
        limit = bytes;
        lookAgainAt = bytes;
        refused.reset();
        failed = false;
    }
    /// The limit applies only while this is on, and only then may isExceeded() be asked. Only for as long as Lua runs
    /// in protected mode: elsewhere an error ends the program
    void setLimited(bool on) { limited = on; }

    /// Whether the script needs more than the limit. May collect the garbage: only where Lua may be called, and in Lua
    /// 5.3 a function of the script for __gc can raise an error
    bool isExceeded(lua_State* L) {
        if (failed || refused) {
            return true;
        }
        if (used <= lookAgainAt) {
            return false;
        }
        lua_gc(L, LUA_GCCOLLECT, 0);
        // Whoever needs nearly all of the limit would otherwise collect all the time
        lookAgainAt = std::max(limit, used + limit / 4);
        return used > limit;
    }

    size_t getUsed() const { return used; }

private:
    static void* allocate(void* data, void* block, size_t oldSize, size_t newSize) {
        auto& self = *static_cast<ScriptMemory*>(data);
        const size_t before = block ? oldSize : 0;  // Without a block it is the kind of the object
        if (self.limited && newSize > before) {
            const size_t most = self.limit + self.limit / 2;
            const auto request = std::pair(block, newSize);
            // Lua asks for the same again after it has collected the garbage. Anything else: it has given up
            self.failed = self.failed || (self.refused && self.refused != request);
            if (self.used > most || newSize - before > most - self.used) {
                self.refused = request;
                return nullptr;
            }
            self.refused.reset();
        }
        void* result = self.allocator(self.allocatorData, block, oldSize, newSize);
        if (result || newSize == 0) {
            self.used = self.used - before + newSize;
        }
        return result;
    }

    lua_Alloc allocator = nullptr;
    void* allocatorData = nullptr;
    size_t used = 0;
    size_t limit = 0;
    size_t lookAgainAt = 0;  ///< Below it nothing is collected to find out what is garbage
    bool limited = false;
    std::optional<std::pair<void*, size_t>> refused;  ///< The last request, if it was
    bool failed = false;                              ///< Another one before it was refused for good
};

}  // namespace xoj::plugin

#endif
