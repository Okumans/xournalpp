#include "ColorIcon.h"

#include <algorithm>  // for min
#include <cmath>      // for M_PI

#include <adwaita.h>  // for AdwStyleManager

#include "util/Color.h"

namespace ColorIcon {
namespace {
struct IconData {
    Color color;
    Style style;
    std::optional<Color> secondaryColor;
};

/// Hairline edge so light inks stay visible on a light card and dark inks on a dark one.
void strokeEdge(cairo_t* cr, const GdkRGBA& fg, double cx, double cy, double r) {
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, r - 0.5, 0, 2 * M_PI);
    cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.22);
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
}

void fillDot(cairo_t* cr, Color color, double cx, double cy, double r) {
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, r, 0, 2 * M_PI);
    Util::cairo_set_source_rgbi(cr, color, 1);
    cairo_fill(cr);
}

void hsvToRgb(double h, double& r, double& g, double& b) {
    // Full saturation and value: only the hue varies around the ring
    const double x = 1 - std::abs(std::fmod(h * 6, 2) - 1);
    switch (static_cast<int>(h * 6) % 6) {
        case 0:
            r = 1, g = x, b = 0;
            break;
        case 1:
            r = x, g = 1, b = 0;
            break;
        case 2:
            r = 0, g = 1, b = x;
            break;
        case 3:
            r = 0, g = x, b = 1;
            break;
        case 4:
            r = x, g = 0, b = 1;
            break;
        default:
            r = 1, g = 0, b = x;
            break;
    }
}

void draw(GtkDrawingArea* area, cairo_t* cr, int width, int height, gpointer userData) {
    const auto* d = static_cast<const IconData*>(userData);
    GdkRGBA fg{0, 0, 0, 1};
#if GTK_CHECK_VERSION(4, 10, 0)
    gtk_widget_get_color(GTK_WIDGET(area), &fg);
#endif
    const double cx = 0.5 * width;
    const double cy = 0.5 * height;
    const double outer = 0.5 * std::min(width, height);

    if (d->style == Style::PICKER) {
        // Hue ring, then the current color inside it
        constexpr int SEGMENTS = 96;
        constexpr double RING = 2.5;
        const double ringR = outer - 0.5 * RING;
        cairo_set_line_width(cr, RING);
        for (int i = 0; i < SEGMENTS; i++) {
            double r = 0, g = 0, b = 0;
            hsvToRgb(static_cast<double>(i) / SEGMENTS, r, g, b);
            cairo_set_source_rgb(cr, r, g, b);
            const double a0 = -M_PI / 2 + 2 * M_PI * i / SEGMENTS;
            // Overlap the segments slightly so no seams show between them
            cairo_new_path(cr);
            cairo_arc(cr, cx, cy, ringR, a0, a0 + 2 * M_PI / SEGMENTS + 0.02);
            cairo_stroke(cr);
        }
        const double dotR = outer - RING - 2;
        fillDot(cr, d->color, cx, cy, dotR);
        strokeEdge(cr, fg, cx, cy, dotR);
        return;
    }

    fillDot(cr, d->color, cx, cy, outer);
    if (d->secondaryColor) {
        // The recolored ink, as the bottom-right quarter of the dot
        cairo_new_path(cr);
        cairo_move_to(cr, cx, cy);
        cairo_arc(cr, cx, cy, outer, 0, M_PI / 2);
        cairo_close_path(cr);
        Util::cairo_set_source_rgbi(cr, d->secondaryColor.value(), 1);
        cairo_fill(cr);
    }
    strokeEdge(cr, fg, cx, cy, outer);
}
}  // namespace

auto newGtkImage(Color color, int size, Style style, std::optional<Color> secondaryColor) -> GtkWidget* {
    GtkWidget* w = gtk_drawing_area_new();
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(w), size);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(w), size);
    gtk_widget_set_halign(w, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(w, GTK_ALIGN_CENTER);
    gtk_widget_set_can_target(w, false);
    gtk_widget_add_css_class(w, "color-icon");
    gtk_drawing_area_set_draw_func(
            GTK_DRAWING_AREA(w), draw, new IconData{color, style, secondaryColor},
            +[](gpointer p) { delete static_cast<IconData*>(p); });
    // The edge follows the foreground color: redraw when the style switches between light and dark
    g_signal_connect_object(
            adw_style_manager_get_default(), "notify::dark",
            G_CALLBACK(+[](GObject*, GParamSpec*, gpointer widget) { gtk_widget_queue_draw(GTK_WIDGET(widget)); }), w,
            GConnectFlags(0));
    return w;
}
}  // namespace ColorIcon
