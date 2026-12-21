#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <cairo.h>

#include "control/settings/SettingsEnums.h"
#include "util/raii/CairoWrappers.h"
#include "util/safe_casts.h"

namespace xoj::gui {

inline double penCursorDiameter(double thickness, double zoom) { return std::min(90.0, thickness * zoom); }

struct PenCursorParams {
    double thickness = 1.0;
    double zoom = 1.0;
    double alpha = 1.0;
    uint32_t colorRgb = 0;
    StylusCursorType cursorType = STYLUS_CURSOR_DOT;
    bool highlightPosition = false;
    uint32_t highlightColorArgb = 0;
    double highlightRadius = 0.0;
    uint32_t highlightBorderColorArgb = 0;
    double highlightBorderWidth = 0.0;
    int scale = 1;
};

struct PenCursorImage {
    xoj::util::CairoSurfaceSPtr surface;
    double hotspot;
};

inline void setSourceRgb(cairo_t* cr, uint32_t rgb, double alpha = 1.0) {
    const double r = ((rgb >> 16U) & 0xFFU) / 255.0;
    const double g = ((rgb >> 8U) & 0xFFU) / 255.0;
    const double b = (rgb & 0xFFU) / 255.0;
    cairo_set_source_rgba(cr, r, g, b, alpha);
}

inline void setSourceArgb(cairo_t* cr, uint32_t argb) {
    const double a = ((argb >> 24U) & 0xFFU) / 255.0;
    setSourceRgb(cr, argb, a);
}

inline PenCursorImage createPenCursorImage(const PenCursorParams& params) {
    const double cursorSize = penCursorDiameter(params.thickness, params.zoom);
    const double dotRadius = cursorSize / 2.0;
    const double ringRadius = std::max(dotRadius, 2.0) + 0.5;
    constexpr double margin = 3.0;
    const int baseSize = std::max(10, ceil_cast<int>(2.0 * ringRadius + 2.0 * margin));
    const int size =
            (params.cursorType == STYLUS_CURSOR_BIG || params.highlightPosition) ? std::max(90, baseSize) : baseSize;
    const double center = size / 2.0;

    auto* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size * params.scale, size * params.scale);
    cairo_surface_set_device_scale(surface, params.scale, params.scale);
    auto* cr = cairo_create(surface);

    if (params.highlightPosition) {
        setSourceArgb(cr, params.highlightColorArgb);
        cairo_arc(cr, center, center, params.highlightRadius, 0, 2.0 * M_PI);
        cairo_fill_preserve(cr);
        setSourceArgb(cr, params.highlightBorderColorArgb);
        cairo_set_line_width(cr, params.highlightBorderWidth);
        cairo_stroke(cr);
    }

    if (params.cursorType == STYLUS_CURSOR_BIG) {
        if (params.alpha != 1.0) {
            setSourceRgb(cr, params.colorRgb, 1.0);
        } else {
            cairo_set_source_rgb(cr, 1, 1, 1);
        }
        cairo_set_line_width(cr, 1.2);

        cairo_move_to(cr, center + 2, center);
        cairo_line_to(cr, center + 2, center - 4);
        cairo_line_to(cr, center + 15, center - 17.5);
        cairo_line_to(cr, center + 19, center - 14);
        cairo_line_to(cr, center + 6, center);

        cairo_close_path(cr);
        cairo_fill_preserve(cr);
        cairo_set_source_rgb(cr, 0, 0, 0);
        cairo_stroke(cr);
    }

    if (params.cursorType != STYLUS_CURSOR_NONE) {
        setSourceRgb(cr, params.colorRgb, params.alpha);
        cairo_arc(cr, center, center, dotRadius, 0, 2.0 * M_PI);
        cairo_fill(cr);

        // Two-tone hairline ring (matching EraserCursor.h) keeps the dot findable on both light and dark canvases
        // without exaggerating the colored ink dot itself.
        cairo_arc(cr, center, center, ringRadius, 0, 2.0 * M_PI);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.9);
        cairo_set_line_width(cr, 2.5);
        cairo_stroke_preserve(cr);
        cairo_set_source_rgb(cr, 0.0, 0.0, 0.0);
        cairo_set_line_width(cr, 1.0);
        cairo_stroke(cr);
    }

    cairo_destroy(cr);
    return {xoj::util::CairoSurfaceSPtr(surface, xoj::util::adopt), center};
}

}  // namespace xoj::gui
