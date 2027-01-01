/*
 * Xournal++
 *
 * The buttons of GTK which open a window for a color or a font, made safe to take away
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <gtk/gtk.h>  // for GtkColorDialogButton, GtkFontDialogButton

namespace xoj::gui {

/**
 * Around a fault of GTK (4.14 to 4.24 at least): GtkColorDialogButton and GtkFontDialogButton hand the answer of their
 * dialog (color_chosen, font_chosen) the button without a reference. A button which leaves its window cancels the
 * dialog, and may be freed before the answer comes from the main loop, which then reads it.
 *
 * So the click asks the dialog of the button here, and a reference is held until the answer has run. All else is as GTK
 * does it: the button cannot be pressed while the window is open, and the window goes when the button leaves its own.
 * Call it once, right after the button is made; for a font button, only at its level GTK_FONT_LEVEL_FONT, the default.
 * For the buttons of a .ui file, the loading does it.
 */
void keepWhileAsking(GtkColorDialogButton* button);
void keepWhileAsking(GtkFontDialogButton* button);

/// Every such button which the builder has made. Builder and GladeGui call it, so that no .ui file has to
void keepDialogButtonsWhileAsking(GtkBuilder* builder);

}  // namespace xoj::gui
