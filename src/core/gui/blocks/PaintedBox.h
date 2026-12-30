/*
 * Xournal++
 *
 * A widget which draws a color of its own behind its children
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>  // for optional

#include <gtk/gtk.h>  // for GtkWidget, GdkRGBA

namespace xoj::blocks {

/// A widget for blocks: the layout manager is whoever makes it gives it
GtkWidget* newPaintedBox();
/// The color behind the children, with a thin line so that a white one is seen on a light panel, or nothing. It is
/// drawn by the widget: no style sheet is made for it
void setPaint(GtkWidget* box, const std::optional<GdkRGBA>& color);

}  // namespace xoj::blocks
