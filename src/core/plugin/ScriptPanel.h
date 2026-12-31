/*
 * Xournal++
 *
 * A panel of the sidebar which a plugin's script has added (xoj.panels.add)
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <cstddef>  // for size_t
#include <memory>   // for shared_ptr
#include <string>   // for string
#include <vector>   // for vector

#include "gui/sidebar/SidebarTabs.h"  // for SidebarTab
#include "model/DocumentTarget.h"     // for DocumentTarget
#include "util/Registration.h"        // for Registration

#include "ScriptRows.h"  // for ListFunctions

class Plugin;
namespace xoj::blocks {
class Block;
class BlockContents;
struct ListState;
}  // namespace xoj::blocks
namespace xoj::gui {
struct ListRow;
}

namespace xoj::plugin {

/// What xoj.panels.add{} says, checked
struct PanelDefinition {
    std::string id;  ///< with the id of the plugin
    std::string label;
    std::string icon;
    std::string accelerator;
    std::vector<std::string> buttons;  ///< Ids of commands
    std::string empty;                 ///< The text in place of an empty list
    ListFunctions list;                ///< Of the list which setRows() makes
};

class ScriptPanel final {
public:
    ScriptPanel(Plugin& plugin, PanelDefinition definition);

    const PanelDefinition& definition() const { return def; }
    void setContent(std::shared_ptr<const blocks::Block> content);
    /// The blocks with what they keep, such as the values of fields
    blocks::BlockContents& getContents() const { return *contents; }
    /// Gone with the panel: no function of its blocks is called any more
    std::weak_ptr<const void> lifetime() const { return alive; }
    size_t countLists() const;
    /// The first list of the panel, or nullptr
    std::shared_ptr<blocks::ListState> getList() const;
    /// The short form of a content with one list
    void setRows(std::vector<gui::ListRow> rows, std::vector<DocumentTarget> targets,
                 std::shared_ptr<const LuaFunction> tables, size_t notShown);
    SidebarTab makeTab(CommandPlace place) const;

private:
    Plugin& plugin;
    const PanelDefinition def;
    const std::shared_ptr<blocks::BlockContents> contents;
    xoj::util::Registration settings;                                   ///< Hears of changed settings
    const std::shared_ptr<const void> alive = std::make_shared<int>();  ///< Gone: no function is called any more
};

}  // namespace xoj::plugin

#endif
