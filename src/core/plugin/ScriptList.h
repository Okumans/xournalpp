/*
 * Xournal++
 *
 * A list whose rows a plugin's script makes
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <cstddef>     // for size_t
#include <functional>  // for function
#include <memory>      // for shared_ptr, enable_shared_from_this
#include <string>      // for string
#include <variant>     // for variant
#include <vector>      // for vector

#include "model/Ids.h"  // for ElementId, LayerId, PageId

class LuaFunction;
class Plugin;
struct lua_State;
namespace xoj::gui {
class ListContents;
class RowList;
struct ListRow;
}  // namespace xoj::gui

namespace xoj::plugin {

/// A place in the document. It may be gone
using DocumentTarget = std::variant<std::monostate, PageId, LayerId, ElementId>;

/// What the script says about the list, checked
struct ListDefinition {
    std::string name;  ///< For the screen reader
    std::string empty;
    std::shared_ptr<const LuaFunction> run;  ///< may be empty, as the one below
    std::shared_ptr<const LuaFunction> toggle;
};

/// The plugin owns it. The widget only knows it weakly, so that none of its functions is called when it has gone
class ScriptList final: public std::enable_shared_from_this<ScriptList> {
public:
    ScriptList(Plugin& plugin, ListDefinition definition);

    const ListDefinition& definition() const { return def; }
    gui::ListContents& getContents() const { return *contents; }
    /// What makes the widget. It may be called when this is gone
    std::function<std::unique_ptr<gui::RowList>()> widgetMaker();

    /**
     * @param targets for each row
     * @param tables a list of the tables which the script gave for the rows
     */
    void setRows(std::vector<gui::ListRow> rows, std::vector<DocumentTarget> targets,
                 std::shared_ptr<const LuaFunction> tables, size_t notShown);
    /// Pushes the table which the script gave for this row, or nil
    void pushRow(lua_State* L, const std::string& id) const;

private:
    /// The user has clicked on the row
    void run(const std::string& id);
    void toggle(const std::string& id, bool on);

    Plugin& plugin;
    const ListDefinition def;
    std::shared_ptr<gui::ListContents> contents;
    std::vector<DocumentTarget> targets;
    std::shared_ptr<const LuaFunction> tables;
};

}  // namespace xoj::plugin

#endif
