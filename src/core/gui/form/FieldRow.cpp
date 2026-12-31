#include "FieldRow.h"

#include <utility>  // for move

#include <adwaita.h>

#include "util/i18n.h"  // for _

#include "Field.h"

namespace xoj::form {

FieldRow::FieldRow(GtkWidget* widget): row(widget, xoj::util::refsink) {
    GtkEventController* focus = gtk_event_controller_focus_new();
    g_signal_connect(focus, "leave", G_CALLBACK(+[](GtkEventControllerFocus*, gpointer d) {
                         if (const auto& left = static_cast<FieldRow*>(d)->listener.left) {
                             left();
                         }
                     }),
                     this);
    watch(focus);
    gtk_widget_add_controller(widget, focus);
}

FieldRow::~FieldRow() {
    for (const auto& object: watched) {
        g_signal_handlers_disconnect_by_data(object.get(), this);
    }
}

void FieldRow::watch(gpointer object) { watched.emplace_back(G_OBJECT(object), xoj::util::ref); }

void FieldRow::describe(const Field& field) {
    auto* preferences = ADW_PREFERENCES_ROW(row.get());
    adw_preferences_row_set_use_markup(preferences, false);
    adw_preferences_row_set_title(preferences, field.getLabel().c_str());
    const std::string& text = field.getDescription();
    if (text.empty()) {
        return;
    }
    if (ADW_IS_ACTION_ROW(preferences)) {
        adw_action_row_set_subtitle(ADW_ACTION_ROW(preferences), text.c_str());
        adw_action_row_set_subtitle_lines(ADW_ACTION_ROW(preferences), 0);
        return;
    }
    GtkWidget* label = gtk_label_new(text.c_str());
    gtk_label_set_wrap(GTK_LABEL(label), true);
    gtk_label_set_max_width_chars(GTK_LABEL(label), 40);
    GtkWidget* popover = gtk_popover_new();
    gtk_popover_set_child(GTK_POPOVER(popover), label);
    GtkWidget* button = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(button), "dialog-information-symbolic");
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(button), popover);
    gtk_widget_set_tooltip_text(button, _("Description"));
    gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
    gtk_widget_add_css_class(button, "flat");
    adw_entry_row_add_suffix(ADW_ENTRY_ROW(preferences), button);
}

void FieldRow::show(json::Value newValue) {
    showing = true;
    value = std::move(newValue);
    display(value);
    showing = false;
}

void FieldRow::changesWith(gpointer widget, const char* signal) {
    watch(widget);
    g_signal_connect_swapped(widget, signal, G_CALLBACK(+[](FieldRow* self) { self->onChanged(); }), this);
}

void FieldRow::onChanged() {
    if (showing) {
        return;
    }
    value = read();
    ownRefusal.clear();
    if (listener.changed) {
        listener.changed();
    }
}

void FieldRow::refuse(std::string why) {
    ownRefusal = std::move(why);
    if (listener.changed) {
        listener.changed();
    }
}

void FieldRow::describeControl(const std::string& text) {
    about = text;
    updateDescription();
}

void FieldRow::sayValue(const std::string& text) {
    saidValue = text;
    updateDescription();
}

void FieldRow::updateDescription() {
    const std::string both = about.empty() || saidValue.empty() ? about + saidValue : saidValue + "\n" + about;
    gtk_accessible_update_property(GTK_ACCESSIBLE(getControl()), GTK_ACCESSIBLE_PROPERTY_DESCRIPTION, both.c_str(), -1);
}

void FieldRow::watchComposing(GtkWidget* text) {
    watch(text);
    g_signal_connect(text, "preedit-changed",
                     G_CALLBACK(+[](GtkWidget*, const char* preedit, gpointer self) {
                         static_cast<FieldRow*>(self)->composing = preedit && *preedit;
                     }),
                     this);
}

void FieldRow::setControl(GtkWidget* widget, const std::string& name) {
    control.reset(widget, xoj::util::ref);
    nameControl(name);
}

std::function<bool()> FieldRow::keepCursor(GtkWidget* text) {
    if (!GTK_IS_TEXT(text)) {
        return [text]() -> bool { return gtk_widget_grab_focus(text); };
    }
    int from = 0;
    int to = 0;
    const bool marked = gtk_editable_get_selection_bounds(GTK_EDITABLE(text), &from, &to);
    const int cursor = gtk_editable_get_position(GTK_EDITABLE(text));
    return [text, marked, from, to, cursor]() -> bool {
        if (!gtk_text_grab_focus_without_selecting(GTK_TEXT(text))) {
            return false;
        }
        if (marked) {
            // The second is where the cursor goes
            gtk_editable_select_region(GTK_EDITABLE(text), cursor == from ? to : from, cursor == from ? from : to);
        } else {
            gtk_editable_set_position(GTK_EDITABLE(text), cursor);
        }
        return true;
    };
}

void FieldRow::nameControl(const std::string& name) {
    gtk_accessible_update_property(GTK_ACCESSIBLE(getControl()), GTK_ACCESSIBLE_PROPERTY_LABEL, name.c_str(), -1);
}

void FieldRow::useTextOf(GtkWidget* editable) {
    GtkWidget* text = editable;
    while (GTK_IS_EDITABLE(text)) {
        GtkEditable* inner = gtk_editable_get_delegate(GTK_EDITABLE(text));
        if (!inner || GTK_WIDGET(inner) == text) {
            break;
        }
        text = GTK_WIDGET(inner);
    }
    control.reset(text, xoj::util::ref);
    // GtkText says so after the input method had its turn: Enter may belong to that
    if (GTK_IS_TEXT(text)) {
        watchComposing(text);
        g_signal_connect_swapped(text, "activate", G_CALLBACK(+[](FieldRow* self) {
                                     if (self->listener.activated) {
                                         self->listener.activated();
                                     }
                                 }),
                                 this);
    }
}

void FieldRow::markRefused(GtkWidget* message) {
    auto* accessible = GTK_ACCESSIBLE(getControl());
    // The line goes around what is drawn with the corners: of a drop down, and of a button which opens a dialog, that
    // is the button inside of it
    GtkWidget* first = gtk_widget_get_first_child(row.get());
    GtkWidget* drawn = first && GTK_IS_BUTTON(first) && !GTK_IS_BUTTON(row.get()) ? first : row.get();
    (message ? gtk_widget_add_css_class : gtk_widget_remove_css_class)(drawn, "field-refused");
    if (message) {
        gtk_widget_add_css_class(row.get(), "error");
        gtk_accessible_update_state(accessible, GTK_ACCESSIBLE_STATE_INVALID, GTK_ACCESSIBLE_INVALID_TRUE, -1);
        // Not ERROR_MESSAGE: that is one widget in GTK 4.14 and a list later, and a wrong end of the arguments crashes
        gtk_accessible_update_relation(accessible, GTK_ACCESSIBLE_RELATION_DESCRIBED_BY, message, nullptr, -1);
    } else {
        gtk_widget_remove_css_class(row.get(), "error");
        gtk_accessible_reset_state(accessible, GTK_ACCESSIBLE_STATE_INVALID);
        gtk_accessible_reset_relation(accessible, GTK_ACCESSIBLE_RELATION_DESCRIBED_BY);
    }
}

}  // namespace xoj::form
