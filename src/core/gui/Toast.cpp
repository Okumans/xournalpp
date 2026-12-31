#include "Toast.h"

namespace xoj::gui {

namespace {
/// Where a long toast keeps what its lines have to fit into (a GWeakRef: the toast may outlive it)
constexpr const char* ROOM = "xoj-toast-room";

/// The overlay takes the reference of adw_toast_new()
void show(AdwToastOverlay* overlay, AdwToast* toast, unsigned seconds) {
    adw_toast_set_timeout(toast, seconds);
    adw_toast_overlay_add_toast(overlay, toast);
}

/**
 * Makes the lines of the text short enough for a toast in this overlay. The overlay asks for the height which the toast
 * has with its natural width, also if it gets less: then the text would stand over the edges
 */
void fitLines(GtkWidget* label, GtkWidget* overlay) {
    constexpr int AROUND = 100;  // Margins, padding and the button which closes it
    constexpr int LONGEST = 60;  // Characters
    constexpr int SHORTEST = 12;
    struct Size {
        int width = 0;
        int height = 0;
    };
    const auto sizeWith = [label](int characters) {
        gtk_label_set_max_width_chars(GTK_LABEL(label), characters);
        Size size;
        gtk_widget_measure(label, GTK_ORIENTATION_HORIZONTAL, -1, nullptr, &size.width, nullptr, nullptr);
        gtk_widget_measure(label, GTK_ORIENTATION_VERTICAL, size.width, nullptr, &size.height, nullptr, nullptr);
        return size;
    };
    const int room = gtk_widget_get_width(overlay) - AROUND;
    int characters = LONGEST;
    Size size = sizeWith(characters);
    while (size.width > room && characters > SHORTEST) {
        size = sizeWith(--characters);
    }
    // The toast is as wide as the longest line may be. Shorter ones, as long as they do not become more: otherwise
    // there is empty space beside the text
    const int height = size.height;
    while (characters > SHORTEST && sizeWith(characters - 1).height == height) {
        --characters;
    }
    gtk_label_set_max_width_chars(GTK_LABEL(label), characters);
}
}  // namespace

void Toast::setText(const std::string& text) const {
    GtkWidget* label = adw_toast_get_custom_title(toast.get());
    if (!label) {
        adw_toast_set_title(toast.get(), text.c_str());
        return;
    }
    gtk_label_set_text(GTK_LABEL(label), text.c_str());
    auto* room = static_cast<GWeakRef*>(g_object_get_data(G_OBJECT(toast.get()), ROOM));
    if (auto* widget = static_cast<GtkWidget*>(g_weak_ref_get(room))) {
        fitLines(label, widget);
        g_object_unref(widget);
    }
}

Toast showToast(AdwToastOverlay* overlay, const std::string& text, unsigned seconds) {
    if (!overlay) {
        return {};
    }
    Toast toast(adw_toast_new(""));
    adw_toast_set_use_markup(toast.get(), false);
    toast.setText(text);
    show(overlay, toast.get(), seconds);
    return toast;
}

Toast newLongToast(GtkWidget* room, const std::string& text, unsigned seconds) {
    // The title of a toast is one line, and cut at its end
    GtkWidget* label = gtk_label_new(text.c_str());
    gtk_label_set_wrap(GTK_LABEL(label), true);
    gtk_label_set_wrap_mode(GTK_LABEL(label), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_justify(GTK_LABEL(label), GTK_JUSTIFY_CENTER);
    gtk_widget_add_css_class(label, "heading");
    gtk_widget_set_margin_top(label, 8);
    gtk_widget_set_margin_bottom(label, 8);
    fitLines(label, room);
    AdwToast* made = adw_toast_new("");
    adw_toast_set_custom_title(made, label);
    adw_toast_set_timeout(made, seconds);
    auto* kept = g_new0(GWeakRef, 1);
    g_weak_ref_init(kept, room);
    g_object_set_data_full(G_OBJECT(made), ROOM, kept, [](gpointer ref) {
        g_weak_ref_clear(static_cast<GWeakRef*>(ref));
        g_free(ref);
    });
    return Toast(made);
}

Toast showLongToast(AdwToastOverlay* overlay, const std::string& text, unsigned seconds) {
    if (!overlay) {
        return {};
    }
    Toast toast = newLongToast(GTK_WIDGET(overlay), text, seconds);
    adw_toast_overlay_add_toast(overlay, toast.get());
    return toast;
}

}  // namespace xoj::gui
