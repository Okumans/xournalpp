/*
 * Xournal++
 *
 * What the canvas draws around a page: the shadow and, for the current page, the frame
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>

#include <cairo.h>    // for cairo_t
#include <gtk/gtk.h>  // for GtkSnapshot

#include "util/Color.h"

/// Draws around the page, never on it. The page's position and size are in canvas pixels.
struct PageFrame {
    /// Width of the frame, which lies right outside of the page
    static constexpr int WIDTH = 2;

    /// The color of the frame. std::nullopt: no frame (not the current page)
    std::optional<Color> color;
    bool shadow = true;
    /// Device pixels per canvas pixel (see Shadow)
    double scale = 1;

    /// Both ways of drawing look the same
    void draw(cairo_t* cr, int left, int top, int width, int height) const;
    void drawNodes(GtkSnapshot* snapshot, double left, double top, int width, int height) const;
};
