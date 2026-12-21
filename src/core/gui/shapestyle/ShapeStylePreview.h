/*
 * Xournal++
 *
 * Small cairo previews for the shape style row: corners, path mode, arrow heads and "no fill"
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <gtk/gtk.h>  // for GtkWidget

#include "model/ShapeTypes.h"  // for ShapeCorners, PathMode, ArrowHead

namespace xoj::shapestyle::preview {

/// A rectangle outline with the given corners, drawn in the widget's foreground colour
GtkWidget* newCorners(ShapeCorners corners);

/// A short 3-point polyline (Sharp) or smooth curve (Curved), drawn in the widget's foreground colour
GtkWidget* newPathMode(PathMode mode);

/// A short horizontal line with `head` at its left (atStart) or right end, drawn by the real ShapeGeometry head code
GtkWidget* newHead(ArrowHead head, bool atStart);

/// A circle crossed by a diagonal: no fill
GtkWidget* newNoFill(int size = 16);

}  // namespace xoj::shapestyle::preview
