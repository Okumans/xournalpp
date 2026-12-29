/*
 * Xournal++
 *
 * Values of scripts as JSON: for what plugins keep in the settings and in documents
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <cstddef>   // for size_t
#include <optional>  // for optional
#include <string>    // for string

#include "util/Json.h"  // for Value, MAX_DEPTH

extern "C" {
#include <lua.h>  // for lua_State
}

namespace xoj::plugin {

/**
 * The value at `index` as JSON. Raises no Lua error and runs no code of the
 * script: tables are read without their metatables. What is on the stack afterwards is left to the caller.
 *
 * Possible are texts of valid UTF-8, finite numbers, true, false, and tables of these, which are lists (keys 1 to n) or
 * have texts as keys. An empty table is an object.
 * @param problem what is wrong, if there is no result
 */
std::optional<xoj::json::Value> toJsonValue(lua_State* L, int index, size_t maxBytes, std::string& problem);
/// The same as text: the same data always give the same one
std::optional<std::string> toJson(lua_State* L, int index, size_t maxBytes, std::string& problem);

/// Room on the stack which pushJson() needs
inline constexpr int JSON_STACK = static_cast<int>(3 * xoj::json::MAX_DEPTH + 4);
/// Tables are new ones. A null is nil: in a table, the key is not there
void pushJson(lua_State* L, const xoj::json::Value& value);

}  // namespace xoj::plugin

#endif
