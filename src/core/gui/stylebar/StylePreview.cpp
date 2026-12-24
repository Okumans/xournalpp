#include "StylePreview.h"

#include <algorithm>  // for min
#include <cmath>      // for M_PI, M_SQRT1_2
#include <cstddef>    // for size_t
#include <cstdint>    // for uint32_t
#include <vector>     // for vector

#include "model/ShapeGeometry.h"  // for closedOutline, linearOutline, OutlinePath, Frame

namespace xoj::stylebar::preview {
namespace {

constexpr double LINE_WIDTH = 1.5;

GdkRGBA foreground(GtkWidget* w) {
    GdkRGBA fg{0, 0, 0, 1};
    gtk_widget_get_color(w, &fg);
    return fg;
}

void pathToCairo(cairo_t* cr, const xoj::shape::OutlinePath& path) {
    cairo_new_path(cr);
    if (path.pts.empty()) {
        return;
    }
    cairo_move_to(cr, path.pts.front().x, path.pts.front().y);
    for (size_t i = 1; i < path.pts.size(); ++i) {
        cairo_line_to(cr, path.pts[i].x, path.pts[i].y);
    }
    if (path.closed) {
        cairo_close_path(cr);
    }
}

void prepare(GtkWidget* w, cairo_t* cr) {
    const GdkRGBA fg = foreground(w);
    cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, fg.alpha);
    cairo_set_line_width(cr, LINE_WIDTH);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
}

GtkWidget* newArea(int w, int h, GtkDrawingAreaDrawFunc fn, gpointer data) {
    GtkWidget* area = gtk_drawing_area_new();
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(area), w);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(area), h);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(area), fn, data, nullptr);
    gtk_widget_set_halign(area, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(area, GTK_ALIGN_CENTER);
    gtk_widget_set_can_target(area, false);
    return area;
}

}  // namespace

GtkWidget* newCorners(ShapeCorners corners) {
    auto draw = +[](GtkDrawingArea* a, cairo_t* cr, int width, int height, gpointer data) {
        prepare(GTK_WIDGET(a), cr);
        const auto c = static_cast<ShapeCorners>(GPOINTER_TO_INT(data));
        xoj::shape::Frame frame;
        frame.centre = {width / 2.0, height / 2.0};
        frame.width = width - 2 * LINE_WIDTH;
        frame.height = height - 2 * LINE_WIDTH;
        pathToCairo(cr, xoj::shape::closedOutline(ShapeKind::Rectangle, frame, c));
        cairo_stroke(cr);
    };
    return newArea(16, 16, draw, GINT_TO_POINTER(static_cast<int>(corners)));
}

GtkWidget* newPathMode(PathMode mode) {
    auto draw = +[](GtkDrawingArea* a, cairo_t* cr, int width, int height, gpointer data) {
        prepare(GTK_WIDGET(a), cr);
        const auto m = static_cast<PathMode>(GPOINTER_TO_INT(data));
        const double padX = 2.5;
        const double yLow = height - 3.5;
        const double yHigh = 3.5;
        const double xMid = width / 2.0;
        if (m == PathMode::Sharp) {
            cairo_set_line_join(cr, CAIRO_LINE_JOIN_MITER);
            cairo_move_to(cr, padX, yLow);
            cairo_line_to(cr, xMid, yHigh);
            cairo_line_to(cr, width - padX, yLow);
        } else {
            const std::vector<xoj::shape::P> pts = {{padX, yLow}, {xMid, yHigh}, {width - padX, yLow}};
            const auto segs = xoj::shape::catmullRomSegments(pts);
            cairo_move_to(cr, pts.front().x, pts.front().y);
            for (const auto& s: segs) {
                cairo_curve_to(cr, s.c1.x, s.c1.y, s.c2.x, s.c2.y, s.p3.x, s.p3.y);
            }
        }
        cairo_stroke(cr);
    };
    return newArea(18, 16, draw, GINT_TO_POINTER(static_cast<int>(mode)));
}

GtkWidget* newHead(ArrowHead head, bool atStart) {
    auto draw = +[](GtkDrawingArea* a, cairo_t* cr, int width, int height, gpointer data) {
        prepare(GTK_WIDGET(a), cr);
        const int v = GPOINTER_TO_INT(data);
        const auto h = static_cast<ArrowHead>(v & 0xff);
        const bool start = (v & 0x100) != 0;
        const double y = height / 2.0;
        // Leave room for the head beyond the tip: a dot is centred on it, a bar crosses it
        const double margin = 4.5;
        std::vector<xoj::shape::P> pts = {{margin, y}, {width - margin, y}};
        const auto paths =
                xoj::shape::linearOutline(pts, start ? h : ArrowHead::None, start ? ArrowHead::None : h, LINE_WIDTH);
        for (size_t i = 0; i < paths.size(); ++i) {
            pathToCairo(cr, paths[i]);
            if (i > 0 && paths[i].fillable) {
                cairo_fill_preserve(cr);
            }
            cairo_stroke(cr);
        }
    };
    return newArea(28, 16, draw, GINT_TO_POINTER(static_cast<int>(head) | (atStart ? 0x100 : 0)));
}

GtkWidget* newNoFill(int size) {
    auto draw = +[](GtkDrawingArea* a, cairo_t* cr, int width, int height, gpointer) {
        prepare(GTK_WIDGET(a), cr);
        const double r = std::min(width, height) / 2.0 - 1;
        cairo_arc(cr, width / 2.0, height / 2.0, r, 0, 2 * M_PI);
        cairo_stroke(cr);
        const double d = r * M_SQRT1_2;
        cairo_move_to(cr, width / 2.0 - d, height / 2.0 + d);
        cairo_line_to(cr, width / 2.0 + d, height / 2.0 - d);
        cairo_stroke(cr);
    };
    return newArea(size, size, draw, nullptr);
}

GtkWidget* newHollowDot(int size) {
    auto draw = +[](GtkDrawingArea* a, cairo_t* cr, int width, int height, gpointer) {
        prepare(GTK_WIDGET(a), cr);
        const double r = std::min(width, height) / 2.0 - 1.5;
        cairo_arc(cr, width / 2.0, height / 2.0, r, 0, 2 * M_PI);
        cairo_stroke(cr);
    };
    return newArea(size, size, draw, nullptr);
}

GtkWidget* newHighlight(Color color) {
    auto draw = +[](GtkDrawingArea* a, cairo_t* cr, int width, int height, gpointer data) {
        const Color color(static_cast<uint32_t>(GPOINTER_TO_UINT(data)));
        // The chip, with the thin edge of the swatches (ColorIcon), so a pale colour is visible on a light bar
        constexpr double EDGE = 1;
        constexpr double RADIUS = 4;
        const double w = width - EDGE;
        const double h = height - EDGE;
        cairo_translate(cr, EDGE / 2, EDGE / 2);
        cairo_new_sub_path(cr);
        cairo_arc(cr, w - RADIUS, RADIUS, RADIUS, -M_PI_2, 0);
        cairo_arc(cr, w - RADIUS, h - RADIUS, RADIUS, 0, M_PI_2);
        cairo_arc(cr, RADIUS, h - RADIUS, RADIUS, M_PI_2, M_PI);
        cairo_arc(cr, RADIUS, RADIUS, RADIUS, M_PI, 3 * M_PI_2);
        cairo_close_path(cr);
        Util::cairo_set_source_rgbi(cr, color);
        cairo_fill_preserve(cr);
        const GdkRGBA fg = foreground(GTK_WIDGET(a));
        cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.25);
        cairo_set_line_width(cr, EDGE);
        cairo_stroke(cr);

        // The letter contrasts with the chip, not with the bar
        const bool lightChip = Util::as_grayscale_color(color) > 0.5F;
        Util::cairo_set_source_rgbi(cr, lightChip ? Colors::black : Colors::white, 0.85);
        cairo_set_line_width(cr, 1.6);
        cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        const double x = w / 2;
        const double top = h * 0.24;
        const double base = h * 0.76;
        const double half = h * 0.23;
        constexpr double BAR = 0.64;  // of the way down
        cairo_move_to(cr, x - half, base);
        cairo_line_to(cr, x, top);
        cairo_line_to(cr, x + half, base);
        cairo_move_to(cr, x - half * BAR, top + (base - top) * BAR);
        cairo_line_to(cr, x + half * BAR, top + (base - top) * BAR);
        cairo_stroke(cr);
    };
    return newArea(20, 18, draw, GUINT_TO_POINTER(static_cast<uint32_t>(color)));
}

}  // namespace xoj::stylebar::preview
