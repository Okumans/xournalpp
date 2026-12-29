#include "BarControl.h"

#include <utility>  // for move

#include "util/GtkUtil.h"  // for setAccessibleLabel

#include "Field.h"

namespace xoj::form {

namespace {
constexpr int CUT_CHARACTERS = 14;
constexpr int LINE_CHARACTERS = 32;
constexpr const char* ESCAPED = "xoj-escaped";

GtkWidget* newLine(const char* text) {
    GtkWidget* label = gtk_label_new(text);
    gtk_label_set_wrap(GTK_LABEL(label), true);
    gtk_label_set_wrap_mode(GTK_LABEL(label), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_max_width_chars(GTK_LABEL(label), LINE_CHARACTERS);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_widget_add_css_class(label, "caption");
    return label;
}
}  // namespace

BarControl::~BarControl() = default;

std::string tooltipOf(const Field& field) {
    return field.getDescription().empty() ? field.getLabel() : field.getLabel() + "\n" + field.getDescription();
}

GtkWidget* newMenuContent(const Field& field) {
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    if (!field.getDescription().empty()) {
        GtkWidget* description = newLine(field.getDescription().c_str());
        gtk_widget_add_css_class(description, "dim-label");
        gtk_box_append(GTK_BOX(box), description);
    }
    return box;
}

GtkWidget* newCutLabel() {
    GtkWidget* label = gtk_label_new("");
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(label), CUT_CHARACTERS);
    gtk_label_set_single_line_mode(GTK_LABEL(label), true);
    return label;
}

void nameWithValue(GtkWidget* button, const Field& field, const std::string& value) {
    xoj::util::gtk::setAccessibleLabel(button, (field.getLabel() + ", " + value).c_str());
}

BarEntry::BarEntry(BarHost& host, const Field& field, std::function<Reading(const std::string&)> read):
        host(host),
        read(std::move(read)),
        box(gtk_box_new(GTK_ORIENTATION_VERTICAL, 4)),
        entry(gtk_entry_new()),
        message(newLine("")) {
    xoj::util::gtk::setAccessibleLabel(entry, field.getLabel().c_str());
    gtk_widget_add_css_class(message, "error");
    gtk_widget_set_visible(message, false);
    gtk_box_append(GTK_BOX(box), entry);
    gtk_box_append(GTK_BOX(box), message);
    host.on(entry, "changed", [this]() {
        if (!resetting) {
            typed = true;
            showMessage("");
        }
    });
}

void BarEntry::closeWith(GtkPopover* menu) {
    popover = menu;
    // The popover closes while the key is down: it is Escape which closes it only if the key still is
    GtkEventController* keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed",
                     G_CALLBACK(+[](GtkEventController* self, guint key, guint, GdkModifierType, gpointer) -> gboolean {
                         g_object_set_data(G_OBJECT(gtk_event_controller_get_widget(self)), ESCAPED,
                                           GINT_TO_POINTER(key == GDK_KEY_Escape));
                         return false;
                     }),
                     nullptr);
    g_signal_connect(keys, "key-released",
                     G_CALLBACK(+[](GtkEventController* self, guint, guint, GdkModifierType, gpointer) {
                         g_object_set_data(G_OBJECT(gtk_event_controller_get_widget(self)), ESCAPED, nullptr);
                     }),
                     nullptr);
    gtk_widget_add_controller(GTK_WIDGET(menu), keys);

    host.on(entry, "activate", [this]() {
        if (const std::string refusal = commit(); refusal.empty()) {
            gtk_popover_popdown(popover);
        } else {
            showMessage(refusal);
        }
    });
    host.on(menu, "show", [this]() {
        g_object_set_data(G_OBJECT(popover), ESCAPED, nullptr);
        reset();
        gtk_widget_grab_focus(entry);  // With all selected: typing replaces the value
    });
    host.on(menu, "closed", [this]() {
        const std::string refusal = g_object_get_data(G_OBJECT(popover), ESCAPED) ? "" : commit();
        reset();
        if (!refusal.empty()) {
            host.tell(refusal);
        }
    });
}

void BarEntry::show(std::string text) {
    held = std::move(text);
    if (!typed) {
        reset();
    }
}

void BarEntry::reset() {
    typed = false;
    if (held != gtk_editable_get_text(GTK_EDITABLE(entry))) {
        resetting = true;
        gtk_editable_set_text(GTK_EDITABLE(entry), held.c_str());
        resetting = false;
    }
    showMessage("");
}

/// @return why it was refused, or an empty text
std::string BarEntry::commit() {
    if (!typed) {
        return {};
    }
    const Reading reading = read(gtk_editable_get_text(GTK_EDITABLE(entry)));
    if (!reading.value) {
        return reading.problem;
    }
    typed = false;  // The stored value may look different
    std::string refusal = host.store(*reading.value, nullptr);
    typed = !refusal.empty();
    return refusal;
}

void BarEntry::showMessage(const std::string& text) {
    if (text.empty() && !gtk_widget_get_visible(message)) {
        return;
    }
    gtk_label_set_text(GTK_LABEL(message), text.c_str());
    gtk_widget_set_visible(message, !text.empty());
    auto* accessible = GTK_ACCESSIBLE(entry);
    if (text.empty()) {
        gtk_widget_remove_css_class(entry, "error");
        gtk_accessible_reset_state(accessible, GTK_ACCESSIBLE_STATE_INVALID);
        gtk_accessible_reset_relation(accessible, GTK_ACCESSIBLE_RELATION_DESCRIBED_BY);
        return;
    }
    gtk_widget_add_css_class(entry, "error");
    gtk_accessible_update_state(accessible, GTK_ACCESSIBLE_STATE_INVALID, GTK_ACCESSIBLE_INVALID_TRUE, -1);
    gtk_accessible_update_relation(accessible, GTK_ACCESSIBLE_RELATION_DESCRIBED_BY, message, nullptr, -1);
    gtk_accessible_announce(accessible, text.c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
}

}  // namespace xoj::form
