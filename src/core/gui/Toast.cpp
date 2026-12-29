#include "Toast.h"

namespace xoj::gui {

namespace {
AdwToast* show(AdwToastOverlay* overlay, AdwToast* toast, unsigned seconds) {
    adw_toast_set_timeout(toast, seconds);
    adw_toast_overlay_add_toast(overlay, toast);
    return toast;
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

AdwToast* showLongToast(AdwToastOverlay* overlay, const std::string& text, unsigned seconds) {
    if (!overlay) {
        return nullptr;
    }
    // The title of a toast is one line, and cut at its end
    GtkWidget* label = gtk_label_new(text.c_str());
    gtk_label_set_wrap(GTK_LABEL(label), true);
    gtk_label_set_wrap_mode(GTK_LABEL(label), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_widget_add_css_class(label, "heading");
    AdwToast* toast = adw_toast_new("");
    adw_toast_set_custom_title(toast, label);
    return show(overlay, toast, seconds);
}

}  // namespace xoj::gui
