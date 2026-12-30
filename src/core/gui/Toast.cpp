#include "Toast.h"

namespace xoj::gui {

namespace {
AdwToast* show(AdwToastOverlay* overlay, AdwToast* toast, unsigned seconds) {
    adw_toast_set_timeout(toast, seconds);
    adw_toast_overlay_add_toast(overlay, toast);
    return toast;
}

/**
 * Makes the lines of the text short enough for a toast in this overlay. The overlay asks for the height which the toast
 * has with its natural width, also if it gets less: then the text would stand over the edges
 */
void fitLines(GtkWidget* label, GtkWidget* overlay) {
    constexpr int AROUND = 100;  // Margins, padding and the button which closes it
    constexpr int LONGEST = 60;  // Characters
    constexpr int SHORTEST = 12;
    const int room = gtk_widget_get_width(overlay) - AROUND;
    for (int characters = LONGEST; characters >= SHORTEST; --characters) {
        gtk_label_set_max_width_chars(GTK_LABEL(label), characters);
        int natural = 0;
        gtk_widget_measure(label, GTK_ORIENTATION_HORIZONTAL, -1, nullptr, &natural, nullptr, nullptr);
        if (natural <= room) {
            break;
        }
    }
}
}  // namespace

AdwToast* showToast(AdwToastOverlay* overlay, const std::string& text, unsigned seconds) {
    if (!overlay) {
        return nullptr;
    }
    AdwToast* toast = adw_toast_new("");
    adw_toast_set_use_markup(toast, false);
    adw_toast_set_title(toast, text.c_str());
    return show(overlay, toast, seconds);
}

AdwToast* newLongToast(GtkWidget* room, const std::string& text, unsigned seconds) {
    // The title of a toast is one line, and cut at its end
    GtkWidget* label = gtk_label_new(text.c_str());
    gtk_label_set_wrap(GTK_LABEL(label), true);
    gtk_label_set_wrap_mode(GTK_LABEL(label), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_widget_add_css_class(label, "heading");
    gtk_widget_set_margin_top(label, 8);
    gtk_widget_set_margin_bottom(label, 8);
    fitLines(label, room);
    AdwToast* toast = adw_toast_new("");
    adw_toast_set_custom_title(toast, label);
    adw_toast_set_timeout(toast, seconds);
    return toast;
}

void setLongToastText(AdwToast* toast, GtkWidget* room, const std::string& text) {
    GtkWidget* label = adw_toast_get_custom_title(toast);
    gtk_label_set_text(GTK_LABEL(label), text.c_str());
    fitLines(label, room);
}

AdwToast* showLongToast(AdwToastOverlay* overlay, const std::string& text, unsigned seconds) {
    if (!overlay) {
        return nullptr;
    }
    AdwToast* toast = newLongToast(GTK_WIDGET(overlay), text, seconds);
    adw_toast_overlay_add_toast(overlay, toast);
    return toast;
}

}  // namespace xoj::gui
