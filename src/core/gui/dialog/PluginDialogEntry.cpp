#include "PluginDialogEntry.h"

#ifdef ENABLE_PLUGINS

#include <algorithm>  // for replace
#include <functional>
#include <utility>  // for move

#include <gtk/gtk.h>

#include "gui/Builder.h"
#include "plugin/Plugin.h"
#include "plugin/PluginController.h"
#include "plugin/PluginPermissions.h"
#include "util/i18n.h"

#include "filesystem.h"  // for path

constexpr auto UI_FILE = "pluginEntry.ui";
constexpr auto UI_WIDGET_NAME = "pluginRow";
/// Of the list of the question: more of it scrolls. A small window makes it smaller
constexpr int QUESTION_LIST_HEIGHT = 240;

/// A line of the question. Not an AdwActionRow: that centers the icon beside a text of many lines
static GtkWidget* questionRow(const char* iconName, const std::string& text) {
    GtkWidget* icon = gtk_image_new_from_icon_name(iconName);
    GtkWidget* label = gtk_label_new(text.c_str());
    gtk_label_set_wrap(GTK_LABEL(label), true);
    gtk_label_set_wrap_mode(GTK_LABEL(label), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_widget_set_hexpand(label, true);
    // The icon stands beside the first line, in any size of the font
    gtk_widget_set_valign(icon, GTK_ALIGN_BASELINE);
    gtk_widget_set_valign(label, GTK_ALIGN_BASELINE);

    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_valign(box, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);
    gtk_widget_set_margin_top(box, 12);
    gtk_widget_set_margin_bottom(box, 12);
    gtk_box_append(GTK_BOX(box), icon);
    gtk_box_append(GTK_BOX(box), label);

    GtkWidget* item = gtk_list_box_row_new();
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(item), false);
    gtk_widget_set_size_request(item, -1, 50);  // As the rows of libadwaita
    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(item), box);
    gtk_accessible_update_relation(GTK_ACCESSIBLE(item), GTK_ACCESSIBLE_RELATION_LABELLED_BY, label, nullptr, -1);
    return item;
}

/// Sets the value of a "property" row, hides the row if there is nothing to show
static void setRowValue(Builder& builder, const char* id, const std::string& value) {
    auto* row = ADW_ACTION_ROW(builder.get(id));
    adw_action_row_set_subtitle(row, value.c_str());
    gtk_widget_set_visible(GTK_WIDGET(row), !value.empty());
}

PluginDialogEntry::PluginDialogEntry(PluginController& controller, std::string id, GladeSearchpath* gladeSearchPath,
                                     AdwPreferencesGroup* group, std::function<void()> showSettings):
        controller(controller),
        id(std::move(id)),
        builder(std::make_unique<Builder>(gladeSearchPath, UI_FILE)),
        showSettings(std::move(showSettings)) {
    row = ADW_EXPANDER_ROW(builder->get(UI_WIDGET_NAME));
    adw_preferences_group_add(group, GTK_WIDGET(row));  // the group takes ownership
    stateSwitch = GTK_SWITCH(builder->get("swEnabled"));
    buttonsSwitch = ADW_SWITCH_ROW(builder->get("rowToolbarButtons"));

    g_signal_connect(stateSwitch, "notify::active", G_CALLBACK(+[](GObject*, GParamSpec*, gpointer d) {
                         auto* self = static_cast<PluginDialogEntry*>(d);
                         if (!self->showing) {
                             self->onSwitchToggled();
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
    g_signal_connect(builder->get("btSettings"), "clicked",
                     G_CALLBACK(+[](GtkButton*, gpointer d) { static_cast<PluginDialogEntry*>(d)->showSettings(); }),
                     this);
}

// The window destroys its widgets before the dialog is deleted: nothing to take back here
PluginDialogEntry::~PluginDialogEntry() { aliveFlag.invalidate(); }

void PluginDialogEntry::onSwitchToggled() {
    const bool wanted = gtk_switch_get_active(stateSwitch);
    if (!wanted) {
        controller.setOn(id, false);
        return;
    }
    if (auto pending = controller.permissionsNeedingApproval(id)) {
        const Plugin* plugin = controller.find(id);
        askPermissionQuestion(plugin ? plugin->getName() : id, *pending);
        return;
    }
    controller.setOn(id, true);
}

void PluginDialogEntry::askPermissionQuestion(const std::string& pluginName,
                                              const xoj::plugin::PermissionSet& requested) {
    GtkRoot* root = gtk_widget_get_root(GTK_WIDGET(row));
    GtkWindow* parent = root && GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : nullptr;

    const std::string heading = FS(_F("Switch on \"{1}\"?") % pluginName);
    std::string body;
    const bool listLines = !requested.isUnlisted() && !requested.isEverything();
    if (requested.isUnlisted()) {
        body = _("This plugin does not say what it needs. It can do everything you can do.");
    } else if (requested.isEverything()) {
        body = _("This plugin asks for everything. It can do everything you can do.");
    } else {
        body = _("This plugin asks to:");
    }

    AdwMessageDialog* dialog = ADW_MESSAGE_DIALOG(adw_message_dialog_new(parent, heading.c_str(), body.c_str()));
    adw_message_dialog_set_heading_use_markup(dialog, false);
    adw_message_dialog_set_body_use_markup(dialog, false);

    if (listLines) {
        std::string note;
        GtkWidget* list = gtk_list_box_new();
        gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
        gtk_widget_set_can_focus(list, false);  // Nothing to press: the keyboard starts at "Cancel"
        gtk_list_box_set_show_separators(GTK_LIST_BOX(list), true);
        gtk_widget_add_css_class(list, "permission-list");  // The card around it has the background and the corners
        for (const auto& info: xoj::plugin::permissionTable()) {
            if (info.permission != xoj::plugin::Permission::EVERYTHING && requested.has(info.permission)) {
                note += requested.questionNote(info);
                GtkWidget* item = questionRow(info.iconName, requested.questionLine(info));
                gtk_list_box_append(GTK_LIST_BOX(list), item);
            }
        }
        // Many programs scroll: the warning below and the buttons stay in sight, also on a small screen
        GtkWidget* scroller = gtk_scrolled_window_new();
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroller), true);
        gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroller), QUESTION_LIST_HEIGHT);
        gtk_widget_set_focusable(scroller, true);  // The keyboard scrolls it
        // A bar which stays, so that one sees that there is more
        gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(scroller), false);
        gtk_widget_add_css_class(scroller, "card");
        gtk_widget_set_overflow(scroller, GTK_OVERFLOW_HIDDEN);
        gtk_widget_set_valign(list, GTK_ALIGN_CENTER);  // One line is less high than the bar makes the card
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), list);

        GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
        gtk_box_append(GTK_BOX(box), scroller);
        if (!note.empty()) {
            GtkWidget* label = gtk_label_new(note.c_str());
            gtk_label_set_wrap(GTK_LABEL(label), true);
            gtk_label_set_justify(GTK_LABEL(label), GTK_JUSTIFY_CENTER);
            gtk_widget_add_css_class(label, "caption");
            gtk_box_append(GTK_BOX(box), label);
        }
        adw_message_dialog_set_extra_child(dialog, box);
    }

    adw_message_dialog_add_response(dialog, "cancel", _("Cancel"));
    adw_message_dialog_add_response(dialog, "enable", _("Switch on"));
    adw_message_dialog_set_default_response(dialog, "cancel");
    adw_message_dialog_set_close_response(dialog, "cancel");

    gtk_window_set_modal(GTK_WINDOW(dialog), true);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog), true);

    struct AnswerState {
        std::function<void(bool)> onAnswer;
        bool handled = false;
    };
    auto* state = new AnswerState{aliveFlag.bind([this, requested](bool approved) {
        if (approved) {
            controller.approveAndSetOn(id, requested);
        } else {
            showing = true;
            gtk_switch_set_active(stateSwitch, false);
            showing = false;
        }
    })};

    g_signal_connect_data(
            dialog, "response", G_CALLBACK(+[](AdwMessageDialog* dlg, const char* response, gpointer data) {
                auto* st = static_cast<AnswerState*>(data);
                if (st->handled) {
                    return;
                }
                st->handled = true;
                const bool approved = g_strcmp0(response, "enable") == 0;
                auto cb = std::move(st->onAnswer);
                g_object_ref(dlg);
                gtk_window_destroy(GTK_WINDOW(dlg));
                g_object_unref(dlg);
                if (cb) {
                    cb(approved);
                }
            }),
            state, +[](gpointer data, GClosure*) { delete static_cast<AnswerState*>(data); },
            static_cast<GConnectFlags>(0));

    gtk_window_present(GTK_WINDOW(dialog));
    // The keyboard starts at "Cancel", which is the default, and not at the list
    if (GtkWidget* cancel = gtk_window_get_default_widget(GTK_WINDOW(dialog))) {
        gtk_widget_grab_focus(cancel);
    }
}

void PluginDialogEntry::show(const PluginCommandsInfo& commands) {
    const Plugin* plugin = controller.find(id);
    if (!plugin) {
        return;
    }
    showing = true;
    const bool on = controller.isOn(id);
    const std::string& problem = plugin->getLoadProblem();
    const std::string& permProblem = controller.getPermissionProblem(id);
    const std::string unknownWarn = plugin->getPermissions().describeUnknownWarning();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), plugin->getName().c_str());

    // Show what the plugin may do right in the collapsed row; why it does not run matters more and wraps fully.
    std::string flatDesc = plugin->getDescription();
    std::replace(flatDesc.begin(), flatDesc.end(), '\n', ' ');
    const std::string permsShort = plugin->getPermissions().describeShort();

    std::string subtitle;
    int subtitleLines = 1;
    if (!problem.empty()) {
        subtitle = problem;
        subtitleLines = 0;
    } else if (!permProblem.empty()) {
        subtitle = permProblem;
        subtitleLines = 0;
    } else if (flatDesc.empty()) {
        subtitle = permsShort;
        subtitleLines = 1;
    } else {
        subtitle = permsShort + " \u00B7 " + flatDesc;
        subtitleLines = 2;
    }
    if (controller.isRestartAdvised(id)) {
        subtitle = _("It has windows of its own: restart Xournal++ to remove it completely.") +
                   (subtitle.empty() ? std::string() : "\n" + subtitle);
        subtitleLines = 0;
    }
    adw_expander_row_set_subtitle_lines(row, subtitleLines);
    description = subtitle;  // Shown by showRunning()
    gtk_widget_set_visible(builder->get("imgFailed"), !problem.empty());
    gtk_widget_set_visible(builder->get("btReload"), on);
    gtk_widget_set_visible(builder->get("btSettings"), on && plugin->hasPreferences());

    std::string permWarning = permProblem;
    if (!unknownWarn.empty()) {
        permWarning += (permWarning.empty() ? "" : "\n") + unknownWarn;
    }
    GtkWidget* permWarnIcon = builder->get("imgPermissionWarning");
    gtk_widget_set_visible(permWarnIcon, !permWarning.empty());
    gtk_widget_set_tooltip_text(permWarnIcon, permWarning.empty() ? nullptr : permWarning.c_str());
    setRowValue(*builder, "rowPermissionWarning", permWarning);
    setRowValue(*builder, "rowPermissions", plugin->getPermissions().describeDetails());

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
    showRunning();

    gtk_switch_set_active(stateSwitch, on);
    gtk_widget_set_sensitive(GTK_WIDGET(stateSwitch), controller.canBeSwitchedOn(id));
    adw_switch_row_set_active(buttonsSwitch, !controller.areButtonsHidden(id));
    showing = false;
}

std::string PluginDialogEntry::describeSince(gint64 since, gint64 now) {
    const auto minutes = static_cast<unsigned long>((now - since) / (60 * G_USEC_PER_SEC));
    if (minutes == 0) {
        return _("for less than a minute");
    }
    if (minutes < 60) {
        return FS(PlaceholderString(ngettext("for {1} minute", "for {1} minutes", minutes)) % minutes);
    }
    const unsigned long hours = minutes / 60;
    return FS(PlaceholderString(ngettext("for {1} hour", "for {1} hours", hours)) % hours);
}

void PluginDialogEntry::showRunning() {
    const Plugin* plugin = controller.find(id);
    const auto programs = plugin ? plugin->getRunningPrograms() : std::vector<Plugin::RunningProgram>();

    // Said in the closed row, so that one does not have to open every plugin to find what is at work
    std::string subtitle = description;
    if (!programs.empty()) {
        const auto count = static_cast<unsigned long>(programs.size());
        const std::string runs = FS(PlaceholderString(ngettext("{1} program runs", "{1} programs run", count)) % count);
        subtitle = subtitle.empty() ? runs : runs + " \u00B7 " + subtitle;
    }
    adw_expander_row_set_subtitle(row, subtitle.c_str());

    // The rows of programs which still run stay: the keyboard may be on one of their buttons
    for (auto it = runningRows.begin(); it != runningRows.end();) {
        if (std::any_of(programs.begin(), programs.end(), [&](const auto& p) { return p.id == it->first; })) {
            ++it;
            continue;
        }
        GtkWidget* gone = GTK_WIDGET(it->second.row);
        GtkWidget* focused = gtk_root_get_focus(gtk_widget_get_root(gone));
        const bool hadFocus = focused && (focused == gone || gtk_widget_is_ancestor(focused, gone));
        adw_expander_row_remove(row, gone);
        it = runningRows.erase(it);
        if (hadFocus) {
            gtk_widget_grab_focus(GTK_WIDGET(stateSwitch));
        }
    }
    for (const auto& program: programs) {
        auto [it, added] = runningRows.try_emplace(program.id);
        RunningRow& shown = it->second;
        if (added) {
            shown.row = ADW_ACTION_ROW(adw_action_row_new());
            adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(shown.row), false);
            const std::string title = FS(_F("Running: {1}") % program.name);
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(shown.row), title.c_str());
            shown.stop = GTK_BUTTON(gtk_button_new_with_label(_("Stop")));
            gtk_widget_set_valign(GTK_WIDGET(shown.stop), GTK_ALIGN_CENTER);
            // A screen reader says what it stops
            const std::string label = FS(_F("Stop {1}") % program.name);
            gtk_accessible_update_property(GTK_ACCESSIBLE(shown.stop), GTK_ACCESSIBLE_PROPERTY_LABEL, label.c_str(),
                                           -1);
            g_object_set_data(G_OBJECT(shown.stop), "program", GINT_TO_POINTER(program.id));
            g_signal_connect(shown.stop, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer d) {
                                 auto* self = static_cast<PluginDialogEntry*>(d);
                                 self->controller.stopProgram(
                                         self->id, GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "program")));
                                 self->showRunning();
                             }),
                             this);
            adw_action_row_add_suffix(shown.row, GTK_WIDGET(shown.stop));
            // The first of the details, in the order of their start. AdwExpanderRow only adds at the end: the list
            // which holds its rows is that of the switch for the toolbar buttons
            if (GtkWidget* list = gtk_widget_get_ancestor(GTK_WIDGET(buttonsSwitch), GTK_TYPE_LIST_BOX)) {
                gtk_list_box_insert(GTK_LIST_BOX(list), GTK_WIDGET(shown.row),
                                    static_cast<int>(runningRows.size()) - 1);
            } else {
                adw_expander_row_add_row(row, GTK_WIDGET(shown.row));
            }
        }
        const std::string since =
                program.stopping ? std::string(_("stopping")) : describeSince(program.since, g_get_monotonic_time());
        adw_action_row_set_subtitle(shown.row, since.c_str());
        // Not made insensitive: the keyboard would lose its place. A second press does nothing
    }
}

void PluginDialogEntry::focus() { gtk_widget_grab_focus(GTK_WIDGET(stateSwitch)); }

#endif
