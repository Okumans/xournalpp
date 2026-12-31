/*
 * Xournal++
 *
 * Lua API: lists of fields, which are the same in a dialog and in the preferences
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <memory>      // for shared_ptr
#include <optional>    // for optional
#include <string>      // for string
#include <vector>    // for vector

#include "gui/form/Form.h"  // for FormField

extern "C" {
#include <lua.h>  // for lua_State
}

class LuaFunction;
class Plugin;

namespace xoj::plugin::api {

/// How many fields a list may have
inline constexpr size_t MAX_FIELDS = 50;

/**
 * The list of fields at `index`. Runs no code of the script.
 * @throw ScriptError which names the field, and the function with `where`
 */
std::vector<xoj::form::FormField> readFields(lua_State* L, int index, const char* where);
/// One field. @throw ScriptError which begins with `where`, such as "xoj.dialog: field 1"
xoj::form::FormField readField(lua_State* L, int index, const std::string& where);
/// The `check` of a field as it is asked: a failing one accepts the value
std::function<std::string(const xoj::json::Value&, const xoj::json::Object&)> makeCheck(
        Plugin& plugin, std::shared_ptr<const LuaFunction> check);
/// How long the list at `index` is, or nothing if it is no table with the keys 1, 2, 3 and so on
std::optional<size_t> lengthOfList(lua_State* L, int index);

/// Raises a Lua error for a key of the first argument, a table, which is not among `known`
void checkKnownFields(lua_State* L, const char* const* known, size_t count, const char* thing);

}  // namespace xoj::plugin::api
