/*
 * Xournal++
 *
 * The preview of a tool of a script: a list of Lua tables, as a Drawing
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <memory>    // for shared_ptr
#include <optional>  // for optional

class Drawing;

extern "C" {
#include <lua.h>  // for lua_State
}

namespace xoj::plugin {

/**
 * What press or move returned, at `index`. Runs no code of the script.
 *
 * A "path" item is for previews only. Every other item is an element as layer:insert() takes it, so that one table
 * serves for both.
 *
 * @return nullopt for nil: the preview stays. An empty pointer for false or an empty list: there is none
 * @throw ScriptError which names the item
 */
std::optional<std::shared_ptr<const Drawing>> readPreview(lua_State* L, int index);

}  // namespace xoj::plugin

#endif
