/*
 * Xournal++
 *
 * A small picture of the application in the look of a theme preset
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>
#include <vector>

#include <cairo.h>    // for cairo_t
#include <gtk/gtk.h>  // for GtkDrawingArea

#include "control/settings/ThemePreset.h"
#include "util/Color.h"

namespace xoj::theme {

/**
 * Draws a preset: a strip of window chrome, the area between the pages, the current page with its frame, some strokes
 * in the inks of the palette, a selection, selected text and search hits, and a part of the next page.
 *
 * The frame, the shadow and the outlines are as wide as on the canvas, unless the picture is too small for that.
 */
class ThemePreview {
public:
    /**
     * Reads the palette file of the preset (the default palette, if that fails: as the application does)
     * @param accent the system accent, if any
     * @param pageShadow whether pages have a shadow (a setting that is not part of the presets)
     */
    ThemePreview(ThemePreset preset, std::optional<Color> accent, bool pageShadow = true);

    /// @param scale device pixels per pixel of the picture
    void draw(cairo_t* cr, int width, int height, double scale) const;

    /// Where things are in a picture of the given size (that is not so small that it is scaled down)
    struct Geometry {
        struct Rect {
            int x;
            int y;
            int width;
            int height;
        };
        Rect chrome;
        Rect page;      ///< The current page, without its frame
        Rect nextPage;  ///< Partly outside of the picture
        Rect selection;
        Rect textSelection;
        Rect searchHit;
        Rect searchHitActive;
    };
    static Geometry geometry(int width, int height);

    /// Makes the drawing area show this preview from now on
    void showIn(GtkDrawingArea* area) const;

private:
    Color color(Color ThemePreset::* member) const;
    Color role(CanvasRole role) const;
    /// The n-th color of the palette, starting over behind the last one
    Color ink(size_t n) const;

    void drawChrome(cairo_t* cr, const Geometry::Rect& area) const;
    void drawHandwriting(cairo_t* cr, const Geometry& geometry) const;
    void drawTextLines(cairo_t* cr, const Geometry& geometry) const;

    ThemePreset preset;
    std::optional<Color> accent;
    bool pageShadow;
    std::vector<Color> inks;
};

}  // namespace xoj::theme
