/*
 * Xournal++
 *
 * The keys which press something, and whether one of them is only held
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <gtk/gtk.h>  // for GtkWidget, guint

namespace xoj::gui {

/**
 * GTK does not tell a new press from a key which repeats itself. A held key is to run one thing, and not also what
 * comes under the keyboard by that, so the keys are heard in the whole window: a press ends when the key goes up,
 * wherever the keyboard is then, or when the window loses the keyboard, as it does not hear of the end after that.
 */
class HeldKeys final {
public:
    HeldKeys() = delete;

    /// Enter and the space bar
    static bool isPress(guint key);
    /// The keys of this window are heard before those who were added to it until now
    static void listenFirst(GtkWidget* widget);
    /// From now on the keys are heard in the window of this widget, also if it gets into one later
    static void watch(GtkWidget* widget);
    /// While a key is being handled: whether it was down already. Of Enter, the space bar and what types a letter or a
    /// sign. @param widget in the window, and watched
    static bool isRepeat(GtkWidget* widget, guint key);
};

}  // namespace xoj::gui
