/*
 * Xournal++
 *
 * What stands behind the rows of a list of a plugin's script
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <cstddef>        // for size_t
#include <memory>         // for shared_ptr, weak_ptr, enable_shared_from_this
#include <string>         // for string
#include <unordered_map>  // for unordered_map
#include <vector>         // for vector

#include "gui/blocks/Containers.h"  // for RowActions
#include "model/DocumentTarget.h"   // for DocumentTarget

class LuaFunction;
class Plugin;
struct lua_State;

namespace xoj::plugin {

/// The functions of a list, checked
struct ListFunctions {
    std::shared_ptr<const LuaFunction> run;  ///< may be empty, as the one below
    std::shared_ptr<const LuaFunction> toggle;
};

/**
 * Those of one set of rows. A block holds it, so it may outlive the panel: then nothing is called any more.
 */
class ScriptRows final: public blocks::RowActions, public std::enable_shared_from_this<ScriptRows> {
public:
    /**
     * @param owner lives as long as the functions may be called
     * @param ids of the rows
     * @param targets for each row
     * @param tables a list of the tables which the script gave for the rows, may be empty if there are none
     */
    ScriptRows(Plugin& plugin, std::weak_ptr<const void> owner, ListFunctions functions,
               const std::vector<std::string>& ids, std::vector<DocumentTarget> targets,
               std::shared_ptr<const LuaFunction> tables);

    /// Pushes the table which the script gave for this row, or nil
    void pushRow(lua_State* L, const std::string& id) const;

    /// The user has clicked on the row
    void run(const std::string& id) const override;
    void toggle(const std::string& id, bool on) const override;

private:
    Plugin& plugin;
    const std::weak_ptr<const void> owner;
    const ListFunctions functions;
    std::unordered_map<std::string, size_t> places;
    const std::vector<DocumentTarget> targets;
    const std::shared_ptr<const LuaFunction> tables;
};

}  // namespace xoj::plugin

#endif
