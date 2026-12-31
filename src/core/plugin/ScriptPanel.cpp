#include "ScriptPanel.h"

#ifdef ENABLE_PLUGINS

#include <utility>  // for move

#include "control/Control.h"           // for Control
#include "control/events/AppEvents.h"  // for AppEvents
#include "control/events/ChangeSet.h"  // for ChangeSet
#include "gui/MainWindow.h"            // for MainWindow
#include "gui/XournalView.h"           // for XournalView
#include "gui/blocks/BlockContents.h"  // for BlockContents
#include "gui/blocks/BlockView.h"      // for BlockView
#include "gui/blocks/Containers.h"     // for makeColumn, makeList, ListSpec, ListState
#include "gui/sidebar/PanelPage.h"     // for PanelPage
#include "gui/widgets/ListContents.h"  // for ListRow

#include "Plugin.h"  // for Plugin

namespace xoj::plugin {

ScriptPanel::ScriptPanel(Plugin& plugin, PanelDefinition definition):
        plugin(plugin), def(std::move(definition)), contents(std::make_shared<blocks::BlockContents>()) {
    setRows({}, {}, nullptr, 0);
    // A setting which is shown has its new value at once, also one which the Preferences have stored
    settings = plugin.getControl()->getEvents().subscribe(
            events::Event::SETTINGS, {[this](const events::ChangeSet& set) {
                                          const auto found = set.settings.find(this->plugin.getId());
                                          if (found == set.settings.end()) {
                                              return;
                                          }
                                          for (const std::string& name: found->second.names) {
                                              if (const auto* field = this->plugin.findField(name)) {
                                                  contents->settingChanged(name, this->plugin.getFieldValue(*field));
                                              }
                                          }
                                      },
                                      {}});
}

void ScriptPanel::setContent(std::shared_ptr<const blocks::Block> content) { contents->set(std::move(content)); }

size_t ScriptPanel::countLists() const { return contents->countStates<blocks::ListState>(); }

std::shared_ptr<blocks::ListState> ScriptPanel::getList() const { return contents->firstState<blocks::ListState>(); }

void ScriptPanel::setRows(std::vector<gui::ListRow> rows, std::vector<DocumentTarget> targets,
                          std::shared_ptr<const LuaFunction> tables, size_t notShown) {
    std::vector<std::string> ids;
    ids.reserve(rows.size());
    for (const gui::ListRow& row: rows) {
        ids.push_back(row.id);
    }
    blocks::ListSpec list;
    list.name = def.label;
    list.empty = def.empty;
    list.rows = std::move(rows);
    list.notShown = notShown;
    list.actions = std::make_shared<ScriptRows>(plugin, alive, def.list, ids, std::move(targets), std::move(tables));
    list.asTab = true;
    blocks::BoxLook look;
    look.isContent = true;
    // No script can give this id
    setContent(blocks::makeColumn("", {blocks::makeList("/rows", std::move(list))}, look));
}

SidebarTab ScriptPanel::makeTab(CommandPlace place) const {
    return {def.id,
            def.label,
            def.icon,
            place,
            [control = plugin.getControl(), contents = this->contents, buttons = def.buttons]() {
                auto leave = [control]() { gtk_widget_grab_focus(control->getWindow()->getXournal()->getWidget()); };
                return std::make_unique<sidebar::PanelPage>(
                        control, std::make_unique<blocks::BlockView>(contents, std::move(leave)), buttons);
            },
            true};
}

}  // namespace xoj::plugin

#endif
