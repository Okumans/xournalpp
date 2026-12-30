#include "ScriptPanel.h"

#ifdef ENABLE_PLUGINS

#include <utility>  // for move

#include "gui/sidebar/PanelPage.h"  // for PanelPage
#include "gui/widgets/RowList.h"    // for RowList

#include "Plugin.h"  // for Plugin

namespace xoj::plugin {

ScriptPanel::ScriptPanel(Plugin& plugin, PanelDefinition definition):
        plugin(plugin), def(std::move(definition)), list(std::make_shared<ScriptList>(plugin, def.list)) {}

SidebarTab ScriptPanel::makeTab(CommandPlace place) const {
    return {def.id,
            def.label,
            def.icon,
            place,
            [control = plugin.getControl(), makeList = list->widgetMaker(), buttons = def.buttons]() {
                return std::make_unique<sidebar::PanelPage>(control, makeList(), buttons);
            },
            true};
}

}  // namespace xoj::plugin

#endif
