/*
 * Xournal++
 *
 * The soft shadow under the pages of the canvas
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cairo.h>    // for cairo_t
#include <gtk/gtk.h>  // for GtkSnapshot

/**
 * Draws the shadow around a page (never under it). The shadow is computed once into a few small images which both
 * ways of drawing place around the page, so that a page looks the same from render nodes and from cairo.
 *
 * `scale` is the device pixels per canvas pixel of the screen. It picks images of 1 or 2 pixels per canvas pixel, so
 * that drawing them is a plain copy. A cairo context does not tell: it may belong to a recording surface.
 */
class Shadow {
public:
    static void drawShadow(cairo_t* cr, int x, int y, int width, int height, double scale);
    static void drawShadowNodes(GtkSnapshot* snapshot, double x, double y, int width, int height, double scale);
    /// How far the shadow reaches beyond the page, to repaint all of it
    static int getShadowBottomRightSize();
    static int getShadowTopLeftSize();
};
