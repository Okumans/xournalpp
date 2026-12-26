#include "PluginDialogEntry.h"

#ifdef ENABLE_PLUGINS

#include <algorithm>  // for replace

#include <gtk/gtk.h>

#include "gui/Builder.h"
#include "plugin/Plugin.h"
#include "util/i18n.h"

#include "filesystem.h"  // for path

class GladeSearchpath;

constexpr auto UI_FILE = "pluginEntry.ui";
constexpr auto UI_WIDGET_NAME = "pluginRow";

/// Sets the value of a "property" row, hides the row if there is nothing to show
static void setRowValue(Builder& builder, const char* id, const std::string& value) {
    auto* row = ADW_ACTION_ROW(builder.get(id));
    adw_action_row_set_subtitle(row, value.c_str());
    gtk_widget_set_visible(GTK_WIDGET(row), !value.empty());
}

/// Adds the folder of the plugin to a list in the settings
static void addTo(std::string& list, const Plugin& plugin) {
    if (!list.empty()) {
        list += ",";
    }
    list.append(char_cast(plugin.getPath().u8string()));
}

PluginDialogEntry::PluginDialogEntry(Plugin* plugin, const PluginCommandsInfo& commands,
                                     GladeSearchpath* gladeSearchPath, AdwPreferencesGroup* group,
                                     std::function<void()> onChanged):
        plugin(plugin), buttonsHidden(commands.toolbarButtonsHidden), onChanged(std::move(onChanged)) {
    Builder builder(gladeSearchPath, UI_FILE);
    auto* row = ADW_EXPANDER_ROW(builder.get(UI_WIDGET_NAME));
    adw_preferences_group_add(group, GTK_WIDGET(row));  // the group takes ownership
    stateSwitch = GTK_SWITCH(builder.get("swEnabled"));

    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), plugin->getName().c_str());

    // The one line under the name is the description with line breaks flattened; the full text is in the details
    std::string description = plugin->getDescription();
    std::replace(description.begin(), description.end(), '\n', ' ');
    // Why it cannot be loaded matters more than what it would do, and has to be read to its end
    if (const std::string& problem = plugin->getLoadProblem(); !problem.empty()) {
        description = problem;
        adw_expander_row_set_subtitle_lines(row, 0);
    }
    adw_expander_row_set_subtitle(row, description.c_str());

    std::string sharedKeys;
    for (const std::string& sentence: commands.sharedKeys) {
        sharedKeys += (sharedKeys.empty() ? "" : "\n") + sentence;
    }
    setRowValue(builder, "rowSharedKeys", sharedKeys);
    gtk_widget_set_visible(builder.get("imgSharedKeys"), !sharedKeys.empty());

    buttonsSwitch = ADW_SWITCH_ROW(builder.get("rowToolbarButtons"));
    gtk_widget_set_visible(GTK_WIDGET(buttonsSwitch), commands.hasToolbarButtons);

    setRowValue(builder, "rowDescription", plugin->getDescription());
    setRowValue(builder, "rowAuthor", plugin->getAuthor());
    setRowValue(builder, "rowVersion", plugin->getVersion());
    setRowValue(builder, "rowPath", char_cast(plugin->getPath().u8string().c_str()));
    // Keeps the wording of the former check button ("default enabled" / "default disabled")
    setRowValue(builder, "rowDefault", plugin->isDefaultEnabled() ? _("Enabled") : _("Disabled"));

    gtk_switch_set_active(stateSwitch, plugin->isEnabled());
    adw_switch_row_set_active(buttonsSwitch, !buttonsHidden);
    for (GObject* control: {G_OBJECT(stateSwitch), G_OBJECT(buttonsSwitch)}) {
        g_signal_connect(control, "notify::active", G_CALLBACK(+[](GObject*, GParamSpec*, gpointer d) {
                             auto* self = static_cast<PluginDialogEntry*>(d);
                             if (self->onChanged) {
                                 self->onChanged();
                             }
                         }),
                         this);
    }
}

auto PluginDialogEntry::isChanged() const -> bool {
    return static_cast<bool>(gtk_switch_get_active(stateSwitch)) != plugin->isEnabled() ||
           static_cast<bool>(adw_switch_row_get_active(buttonsSwitch)) == buttonsHidden;
}

void PluginDialogEntry::focus() { gtk_widget_grab_focus(GTK_WIDGET(stateSwitch)); }

auto PluginDialogEntry::getName() const -> const std::string& { return plugin->getName(); }

void PluginDialogEntry::saveSettings(std::string& pluginEnabled, std::string& pluginDisabled,
                                     std::string& buttonsHidden) {
    if (!adw_switch_row_get_active(buttonsSwitch)) {
        addTo(buttonsHidden, *plugin);
    }
    const bool state = gtk_switch_get_active(stateSwitch);
    if (state != plugin->isDefaultEnabled()) {
        addTo(state ? pluginEnabled : pluginDisabled, *plugin);
    }
}

#endif
