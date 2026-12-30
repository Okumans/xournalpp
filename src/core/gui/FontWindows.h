/*
 * Xournal++
 *
 * What the windows for fonts are opened with
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>  // for unique_ptr

#include <gtk/gtk.h>  // for GtkFontDialogButton, PangoFontDescription

/**
 * A stored font may have a name which is no installed font, such as "Sans": GTK's window for fonts then opens with
 * nothing chosen. So every such window is opened with the font which Pango draws for the name. The stored name stays
 * until the user chooses another family.
 *
 * Before GTK 4.18 the window selects the first family of its list, whichever installed one it is given. There it gets
 * the stored name, with which nothing is chosen: else "OK" would change the font.
 */
namespace xoj::fonts {

/// Whether GTK's window for fonts selects the font which it is given
bool windowSelectsTheFont();

struct DescriptionDeleter {
    void operator()(PangoFontDescription* d) const { pango_font_description_free(d); }
};
using Description = std::unique_ptr<PangoFontDescription, DescriptionDeleter>;

/// What a window for fonts is opened with: `stored` with the family which is drawn for it
Description shownFont(const PangoFontDescription* stored);

/// What to keep when the window, opened for `stored`, answers `chosen`
Description chosenFont(const PangoFontDescription* stored, const PangoFontDescription* chosen);

/// The same for a button which opens such a window: setFont() in place of gtk_font_dialog_button_set_font_desc()
void setFont(GtkFontDialogButton* button, const PangoFontDescription* stored);
/// What to keep. nullptr if the button has no font
Description getFont(GtkFontDialogButton* button);

}  // namespace xoj::fonts
