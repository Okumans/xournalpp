/*
 * Xournal++
 *
 * A widget which shows a picture. It makes a copy in the size of the screen beside the main thread, so that a large
 * picture neither holds up the window nor fills the graphics card
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string

#include <gtk/gtk.h>  // for GtkWidget

#include "Block.h"    // for Align
#include "Picture.h"  // for Picture

namespace xoj::blocks {

GtkWidget* newPictureView();
/// @param label what a screen reader says in its place
void showPicture(GtkWidget* view, const Picture& picture, const std::string& label);
/// Where it stands if the widget is wider than it
void setPictureAlign(GtkWidget* view, Align align);

}  // namespace xoj::blocks
