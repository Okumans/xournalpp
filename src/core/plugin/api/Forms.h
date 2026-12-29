/*
 * Xournal++
 *
 * Lua API: lists of fields, which are the same in a dialog and in the preferences
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <vector>  // for vector

#include "gui/form/Form.h"  // for FormField

extern "C" {
#include <lua.h>  // for lua_State
}

namespace xoj::plugin::api {

/// How many fields a list may have
inline constexpr size_t MAX_FIELDS = 50;

/**
 * The list of fields at `index`. Runs no code of the script.
 * @throw ScriptError which names the field, and the function with `where`
 */
std::vector<xoj::form::FormField> readFields(lua_State* L, int index, const char* where);

/// Raises a Lua error for a key of the first argument, a table, which is not among `known`
void checkKnownFields(lua_State* L, const char* const* known, size_t count, const char* thing);

}  // namespace xoj::plugin::api
