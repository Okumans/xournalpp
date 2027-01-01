#include "PluginDialog.h"

#ifdef ENABLE_PLUGINS

#include <algorithm>
#include <string>  // for string

#include <adwaita.h>
#include <glib.h>

#include "control/Control.h"                   // for Control
#include "control/commands/CommandRegistry.h"  // for CommandRegistry
#include "gui/Builder.h"
#include "gui/MainWindow.h"
#include "gui/dialog/PluginDialogEntry.h"  // for PluginDialogEntry
#include "gui/menus/SharedKeys.h"
#include "plugin/Plugin.h"            // for Plugin
#include "plugin/PluginController.h"  // for PluginController

constexpr auto UI_FILE = "plugin.ui";
constexpr auto UI_DIALOG_NAME = "pluginDialog";

PluginDialog::PluginDialog(Control* control, PluginController& plugins): control(control), controller(plugins) {
    Builder builder(control->getGladeSearchPath(), UI_FILE);
    window.reset(GTK_WINDOW(builder.get(UI_DIALOG_NAME)));

    toastOverlay = ADW_TOAST_OVERLAY(builder.get("toastOverlay"));
    auto* group = ADW_PREFERENCES_GROUP(builder.get("pluginGroup"));

    // Alphabetical, so that a plugin is easy to find regardless of the order the folders were scanned in
    std::vector<std::string> ids = controller.getIds();
    std::stable_sort(ids.begin(), ids.end(), [this](const std::string& a, const std::string& b) {
        return g_utf8_collate(controller.find(a)->getName().c_str(), controller.find(b)->getName().c_str()) < 0;
    });
    for (const std::string& id: ids) {
        entries.push_back(std::make_unique<PluginDialogEntry>(controller, id, control->getGladeSearchPath(), group,
                                                              [this, id]() { showSettings(id); }));
    }
    refresh();
    listening = controller.listen([this](const std::string&) { refresh(); });
    refreshRunning = g_timeout_add(
            500,
            +[](gpointer d) -> gboolean {
                for (auto& entry: static_cast<PluginDialog*>(d)->entries) {
                    entry->showRunning();
                }
                return G_SOURCE_CONTINUE;
            },
            this);

    auto* stack = GTK_STACK(builder.get("contentStack"));
    gtk_stack_set_visible_child_name(stack, entries.empty() ? "empty" : "list");

    // The first switch is the thing most people come here for: start there
    if (!entries.empty()) {
        entries.front()->focus();
    }
}

void PluginDialog::showSettings(const std::string& id) { control->showPluginSettings(id, window.get(), toastOverlay); }

void PluginDialog::refresh() {
    const CommandRegistry& commands = control->getCommands();
    for (auto& entry: entries) {
        const std::string& id = entry->getId();
        PluginCommandsInfo info;
        info.hasToolbarButtons = std::ranges::any_of(commands.getCommands(), [&](const Command* c) {
            return c->spec.group.id == id && !c->spec.toolbarName.empty();
        });
        info.sharedKeys =
                xoj::menu::describeSharedKeys(commands, id, gtk_window_get_application(control->getGtkWindow()),
                                              control->getWindow()->getMenuModel());
        entry->show(info);
    }
}

#endif
