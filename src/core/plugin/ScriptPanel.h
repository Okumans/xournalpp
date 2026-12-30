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

#include <memory>  // for shared_ptr
#include <string>  // for string
#include <vector>  // for vector

#include "gui/sidebar/SidebarTabs.h"  // for SidebarTab

#include "ScriptList.h"  // for ListDefinition, ScriptList

class Plugin;

namespace xoj::plugin {

/// What xoj.panels.add{} says, checked
struct PanelDefinition {
    std::string id;  ///< with the id of the plugin
    std::string label;
    std::string icon;
    std::string accelerator;
    std::vector<std::string> buttons;  ///< Ids of commands
    ListDefinition list;               ///< What it holds
};

class ScriptPanel final {
public:
    ScriptPanel(Plugin& plugin, PanelDefinition definition);

    const PanelDefinition& definition() const { return def; }
    ScriptList& getList() const { return *list; }
    SidebarTab makeTab(CommandPlace place) const;

private:
    Plugin& plugin;
    const PanelDefinition def;
    const std::shared_ptr<ScriptList> list;
};

}  // namespace xoj::plugin

#endif
