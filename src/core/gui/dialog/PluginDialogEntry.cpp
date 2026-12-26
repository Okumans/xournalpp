#include "PluginDialogEntry.h"

#ifdef ENABLE_PLUGINS

#include <algorithm>  // for replace
#include <utility>    // for move

#include <gtk/gtk.h>

#include "gui/Builder.h"
#include "plugin/Plugin.h"
#include "plugin/PluginController.h"
#include "util/i18n.h"

#include "filesystem.h"  // for path

constexpr auto UI_FILE = "pluginEntry.ui";
constexpr auto UI_WIDGET_NAME = "pluginRow";

/// Sets the value of a "property" row, hides the row if there is nothing to show
static void setRowValue(Builder& builder, const char* id, const std::string& value) {
    auto* row = ADW_ACTION_ROW(builder.get(id));
    adw_action_row_set_subtitle(row, value.c_str());
    gtk_widget_set_visible(GTK_WIDGET(row), !value.empty());
}

PluginDialogEntry::PluginDialogEntry(PluginController& controller, std::string id, GladeSearchpath* gladeSearchPath,
                                     AdwPreferencesGroup* group):
        controller(controller), id(std::move(id)), builder(std::make_unique<Builder>(gladeSearchPath, UI_FILE)) {
    row = ADW_EXPANDER_ROW(builder->get(UI_WIDGET_NAME));
    adw_preferences_group_add(group, GTK_WIDGET(row));  // the group takes ownership
    stateSwitch = GTK_SWITCH(builder->get("swEnabled"));
    buttonsSwitch = ADW_SWITCH_ROW(builder->get("rowToolbarButtons"));

    g_signal_connect(stateSwitch, "notify::active", G_CALLBACK(+[](GObject*, GParamSpec*, gpointer d) {
                         auto* self = static_cast<PluginDialogEntry*>(d);
                         if (!self->showing) {
                             self->controller.setOn(self->id, gtk_switch_get_active(self->stateSwitch));
                         }
                     }),
                     this);
    g_signal_connect(buttonsSwitch, "notify::active", G_CALLBACK(+[](GObject*, GParamSpec*, gpointer d) {
                         auto* self = static_cast<PluginDialogEntry*>(d);
                         if (!self->showing) {
                             self->controller.setButtonsHidden(self->id,
                                                               !adw_switch_row_get_active(self->buttonsSwitch));
                         }
                     }),
                     this);
    g_signal_connect(builder->get("btReload"), "clicked", G_CALLBACK(+[](GtkButton*, gpointer d) {
                         auto* self = static_cast<PluginDialogEntry*>(d);
                         self->controller.reload(self->id);
                     }),
                     this);
}

// The window destroys its widgets before the dialog is deleted: nothing to take back here
PluginDialogEntry::~PluginDialogEntry() = default;

void PluginDialogEntry::show(const PluginCommandsInfo& commands) {
    const Plugin* plugin = controller.find(id);
    if (!plugin) {
        return;
    }
    showing = true;
    const bool on = controller.isOn(id);
    const std::string& problem = plugin->getLoadProblem();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), plugin->getName().c_str());

    // The one line under the name is the description with line breaks flattened; the full text is in the details.
    // Why it does not run, or not entirely, matters more, and has to be read to its end.
    std::string subtitle = plugin->getDescription();
    std::replace(subtitle.begin(), subtitle.end(), '\n', ' ');
    if (!problem.empty()) {
        subtitle = problem;
    }
    if (controller.isRestartAdvised(id)) {
        subtitle = _("It has windows of its own: restart Xournal++ to remove it completely.") +
                   (subtitle.empty() ? std::string() : "\n" + subtitle);
    }
    adw_expander_row_set_subtitle_lines(row, problem.empty() && !controller.isRestartAdvised(id) ? 1 : 0);
    adw_expander_row_set_subtitle(row, subtitle.c_str());
    gtk_widget_set_visible(builder->get("imgFailed"), !problem.empty());
    gtk_widget_set_visible(builder->get("btReload"), on);

    std::string sharedKeys;
    for (const std::string& sentence: commands.sharedKeys) {
        sharedKeys += (sharedKeys.empty() ? "" : "\n") + sentence;
    }
    setRowValue(*builder, "rowSharedKeys", sharedKeys);
    gtk_widget_set_visible(builder->get("imgSharedKeys"), !sharedKeys.empty());

    gtk_widget_set_visible(GTK_WIDGET(buttonsSwitch), commands.hasToolbarButtons);

    setRowValue(*builder, "rowDescription", plugin->getDescription());
    setRowValue(*builder, "rowAuthor", plugin->getAuthor());
    setRowValue(*builder, "rowVersion", plugin->getVersion());
    setRowValue(*builder, "rowPath", char_cast(plugin->getPath().u8string().c_str()));
    // Keeps the wording of the former check button ("default enabled" / "default disabled")
    setRowValue(*builder, "rowDefault", plugin->isDefaultEnabled() ? _("Enabled") : _("Disabled"));

    gtk_switch_set_active(stateSwitch, on);
    adw_switch_row_set_active(buttonsSwitch, !controller.areButtonsHidden(id));
    showing = false;
}

void PluginDialogEntry::focus() { gtk_widget_grab_focus(GTK_WIDGET(stateSwitch)); }

#endif
