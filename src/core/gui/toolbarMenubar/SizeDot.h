/*
 * Xournal++
 *
 * The "stroke width" dots: a filled circle whose diameter grows with the tool size. One painter shared by the header
 * size popover and the shape style row, so both show the same circles.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <gio/gio.h>  // for GAction
#include <gtk/gtk.h>  // for GtkWidget

#include "control/ToolEnums.h"  // for ToolSize

namespace xoj::toolbar {

/// The translated name of a size ("Very Fine" ... "Very Thick", the strings the menus and the status line use): the
/// tooltip and accessible label of its control
const char* toolSizeName(ToolSize size);

/// A square drawing area of `pixels` showing the dot of `size`, in the colour of the widget's text (it follows the
/// button state: accent when checked, dimmed when insensitive). TOOL_SIZE_NONE draws nothing.
GtkWidget* newSizeDot(ToolSize size, int pixels);

/// Change the size a dot made by newSizeDot() shows
void setSizeDot(GtkWidget* dot, ToolSize size);

/// The size a dot made by newSizeDot() shows
ToolSize getSizeDot(GtkWidget* dot);

/// A dot that always shows the state of `sizeAction` (Action::TOOL_SIZE): keyboard shortcuts and tool changes move it
GtkWidget* newSizeDotFollowing(GAction* sizeAction, int pixels);

}  // namespace xoj::toolbar
