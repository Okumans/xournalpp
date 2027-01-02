/*
 * Xournal++
 *
 * The keys of buttons
 *
 * @license GNU GPLv2 or later
 */

#include "ButtonKeys.h"

#include <utility>  // for move

#include "gui/inputdevices/BareKeyShortcuts.h"  // for latinKeyval
#include "gui/widgets/HeldKeys.h"               // for HeldKeys

namespace xoj::blocks {
namespace {

/// Shift apart: on some layouts it types the digits
constexpr auto MODIFIERS = GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK | GDK_META_MASK;

/// The shortcut which this key can be: a letter, a digit or the space bar, also of the number pad
guint shortcutOf(guint key) {
    const gunichar letter = gdk_keyval_to_unicode(key);
    if (letter == ' ') {
        return GDK_KEY_space;
    }
    return letter < 128 && g_ascii_isalnum(static_cast<char>(letter)) ? g_ascii_tolower(static_cast<char>(letter)) : 0;
}

bool isDigit(guint shortcut) { return shortcut < 128 && g_ascii_isdigit(static_cast<char>(shortcut)); }

/// What the key at this place is called on a Latin layout, for a key which typed no shortcut
guint shortcutByPlace(GtkWidget* area, guint key, guint keycode) {
    const gunichar typed = gdk_keyval_to_unicode(key);
    if (!typed || keycode == 0) {
        return 0;
    }
    const guint placed = shortcutOf(xoj::keys::latinKeyval(gtk_widget_get_display(area), keycode, 0, key));
    // A sign or a letter of a Latin layout stands for itself: by the place only the number row, as the French & where
    // Shift types 1. Thai, Cyrillic and the like are no layouts to type a shortcut on
    const GUnicodeScript script = g_unichar_get_script(typed);
    const bool latin = script == G_UNICODE_SCRIPT_LATIN || script == G_UNICODE_SCRIPT_COMMON;
    return !latin || isDigit(placed) ? placed : 0;
}

/// Whether Space presses the widget itself
bool takesSpace(GtkWidget* focus) {
    return GTK_IS_BUTTON(focus) || GTK_IS_SWITCH(focus) || GTK_IS_CHECK_BUTTON(focus) ||
           gtk_widget_get_ancestor(focus, GTK_TYPE_LIST_VIEW);
}

}  // namespace

ButtonKeys::ButtonKeys(GtkWidget* area, std::function<std::string(guint)> find,
                       std::function<void(const std::string&)> press):
        area(area), find(std::move(find)), press(std::move(press)) {
    g_signal_connect(area, "notify::root", G_CALLBACK(+[](GtkWidget*, GParamSpec*, gpointer self) {
                         static_cast<ButtonKeys*>(self)->attach();
                     }),
                     this);
    attach();
}

ButtonKeys::~ButtonKeys() {
    g_signal_handlers_disconnect_by_data(area, this);
    detach();
}

void ButtonKeys::detach() {
    if (controller) {
        g_signal_handlers_disconnect_by_data(controller.get(), this);
        if (GtkWidget* window = gtk_event_controller_get_widget(controller.get())) {
            gtk_widget_remove_controller(window, controller.get());
        }
        controller.reset();
    }
}

void ButtonKeys::attach() {
    detach();
    GtkRoot* window = gtk_widget_get_root(area);
    if (!window) {
        return;
    }
    // Added after the one of the accelerators, so it comes first
    controller.reset(gtk_event_controller_key_new(), xoj::util::ref);
    gtk_event_controller_set_propagation_phase(controller.get(), GTK_PHASE_CAPTURE);
    g_signal_connect(controller.get(), "key-pressed",
                     G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint keycode, GdkModifierType state,
                                    gpointer self) -> gboolean {
                         return static_cast<ButtonKeys*>(self)->keyPressed(key, keycode, state);
                     }),
                     this);
    gtk_widget_add_controller(GTK_WIDGET(window), controller.get());
    // Which keys are held is to be known by then
    xoj::gui::HeldKeys::listenFirst(area);
}

bool ButtonKeys::keyPressed(guint key, guint keycode, GdkModifierType state) {
    GtkRoot* window = gtk_widget_get_root(area);
    GtkWidget* focus = window ? gtk_root_get_focus(window) : nullptr;
    if (!focus || !gtk_widget_get_mapped(area) || !gtk_widget_is_ancestor(focus, area) || GTK_IS_EDITABLE(focus) ||
        GTK_IS_TEXT_VIEW(focus) || gtk_widget_has_css_class(focus, "blocks-drawing") || (state & MODIFIERS)) {
        return false;
    }
    guint wanted = shortcutOf(key);
    const bool shift = state & GDK_SHIFT_MASK;
    if (!wanted && !shift) {
        wanted = shortcutByPlace(area, key, keycode);
    }
    if (shift && !isDigit(wanted)) {
        return false;
    }
    if (!wanted || (wanted == GDK_KEY_space && takesSpace(focus))) {
        return false;
    }
    const std::string block = find(wanted);
    if (block.empty()) {
        return false;
    }
    if (!xoj::gui::HeldKeys::isRepeat(area, key, keycode)) {
        press(block);
    }
    return true;
}

}  // namespace xoj::blocks
