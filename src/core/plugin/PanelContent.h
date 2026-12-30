/*
 * Xournal++
 *
 * Lua API: reads the rows of a list and the blocks of a panel out of the tables of a script
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <cstddef>  // for size_t
#include <memory>   // for shared_ptr, weak_ptr
#include <string>   // for string
#include <vector>   // for vector

#include "gui/widgets/ListContents.h"  // for ListRow
#include "model/DocumentTarget.h"      // for DocumentTarget
#include "plugin/ScriptRows.h"         // for ListFunctions

class LuaFunction;
class Plugin;
struct lua_State;
namespace xoj::blocks {
class Block;
}

namespace xoj::plugin::api {

/// The rows as a script gave them, read
struct ScriptRowData {
    std::vector<gui::ListRow> rows;
    std::vector<DocumentTarget> targets;
    std::shared_ptr<const LuaFunction> tables;  ///< A list of the tables, in a list of our own
    size_t notShown = 0;
};

/**
 * @param index of the list of rows on the stack
 * @param canToggle whether rows may have a box
 * @param owner of the "toggle" which they need, such as "panel"
 * @param where begins each message, such as "Panel:setRows: "
 * @throw ScriptError
 */
ScriptRowData readRows(lua_State* L, int index, const Plugin& plugin, bool canToggle, const char* owner,
                       const std::string& where, size_t most);

/// The name of an icon, or the path of an image in the folder of the plugin. @throw ScriptError
std::string findIcon(const Plugin& plugin, const std::string& name, const std::string& where);

/**
 * The content of a panel from the table at `index`
 * @param owner gone: no function of these blocks is called any more
 * @throw ScriptError, with the place
 */
std::shared_ptr<const blocks::Block> readContent(lua_State* L, int index, Plugin& plugin,
                                                 std::weak_ptr<const void> owner);

/// The id of a row at `index`: a text, or a number which is whole, as 3 and 3.0. Empty: it is something else
std::string readId(lua_State* L, int index);

}  // namespace xoj::plugin::api

#endif
