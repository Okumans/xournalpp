/*
 * Xournal++
 *
 * The values of the properties of elements (see model/kinds/ElementKind.h) in Lua
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <string>  // for string

#include "model/kinds/ElementKind.h"  // for PropertyValue, ValueType
#include "util/Color.h"               // for Color

extern "C" {
#include <lua.h>  // for lua_State
}

namespace xoj::plugin {

/// Pushes the one value for "the words differ", which is equal to nothing else
void pushMixed(lua_State* L);
void pushValue(lua_State* L, const xoj::kinds::PropertyValue& value);
/// `0xRRGGBB`: a color never says how opaque it is
void pushColor(lua_State* L, Color color);

/**
 * Reads what a script gives for a property. Runs no code of the script. Whether the value is a possible one for the
 * property is for that to say.
 * @param now what it has. A new color is as opaque as this one
 * @throw ScriptError if it is no value of this type
 */
xoj::kinds::PropertyValue readValue(lua_State* L, int index, xoj::kinds::ValueType type,
                                    const xoj::kinds::PropertyValue& now = xoj::kinds::None{});
/// @throw ScriptError if it is not a finite number of a size which is of use on a page
double readNumber(lua_State* L, int index);
/// @throw ScriptError if it is not one, or no valid UTF-8
std::string readText(lua_State* L, int index);
/// @param alpha which it gets
Color readColor(lua_State* L, int index, uint8_t alpha = 0xff);

}  // namespace xoj::plugin

#endif
