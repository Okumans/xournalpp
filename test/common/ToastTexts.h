/*
 * Xournal++
 *
 * Reading the short messages which are on screen
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>
#include <vector>

#include <adwaita.h>

namespace xoj::test {

namespace detail {
inline void collectTexts(GtkWidget* widget, bool inToast, std::vector<std::string>& texts) {
    inToast = inToast || g_strcmp0(gtk_widget_get_css_name(widget), "toast") == 0;
    if (inToast && GTK_IS_LABEL(widget) && gtk_widget_get_visible(widget)) {
        const char* text = gtk_label_get_text(GTK_LABEL(widget));
        if (text && *text) {
            texts.emplace_back(text);
        }
    }
    for (GtkWidget* c = gtk_widget_get_first_child(widget); c; c = gtk_widget_get_next_sibling(c)) {
        collectTexts(c, inToast, texts);
    }
}
}  // namespace detail

/// The texts of the toasts in the overlay, and of their buttons
inline std::vector<std::string> toastTexts(AdwToastOverlay* overlay) {
    std::vector<std::string> texts;
    detail::collectTexts(GTK_WIDGET(overlay), false, texts);
    return texts;
}

}  // namespace xoj::test
