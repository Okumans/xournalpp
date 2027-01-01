/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * The stroke which is drawn along the ruler or the compass, while it is drawn
 *
 * @license GNU GPLv2 or later
 */

#include <memory>

#include <cairo.h>
#include <gtest/gtest.h>

#include "control/zoom/ZoomControl.h"
#include "model/Setsquare.h"
#include "model/Stroke.h"
#include "view/Repaintable.h"
#include "view/SetsquareView.h"
#include "view/overlays/OverlayView.h"

namespace {

/// A dark page of 200 x 200
class DarkPage final: public xoj::view::Repaintable {
public:
    explicit DarkPage(ZoomControl* zoom): zoom(zoom) {}
    Range getVisiblePart() const override { return Range(0, 0, 200, 200); }
    double getZoom() const override { return 1.0; }
    ZoomControl* getZoomControl() const override { return zoom; }
    double getWidth() const override { return 200; }
    double getHeight() const override { return 200; }
    xoj::util::Point<double> toWidgetCoordinates(const xoj::util::Point<double>& p) const override { return p; }
    xoj::util::Rectangle<double> toWidgetCoordinates(const xoj::util::Rectangle<double>& r) const override { return r; }
    void flagDirtyRegion(const Range&) const override {}
    void drawAndDeleteToolView(xoj::view::ToolView*, const Range&) override {}
    void deleteOverlayView(xoj::view::OverlayView*, Range) override {}
    cairo_operator_t getHighlighterOperator() const override { return CAIRO_OPERATOR_SCREEN; }

private:
    ZoomControl* zoom;
};

TEST(GeometryToolViewGtk, aHighlighterAlongTheToolIsSeenOnADarkPage) {
    ZoomControl zoom;
    DarkPage page(&zoom);
    // Far from the page: only the stroke is on it
    Setsquare setsquare(8.0, 0.0, 5000.0, 5000.0);
    Stroke stroke;
    stroke.setToolType(StrokeTool::HIGHLIGHTER);
    stroke.setColor(Color(0xffffff00U));
    stroke.setWidth(20);
    stroke.addPoint(Point(20, 100));
    stroke.addPoint(Point(180, 100));
    setsquare.setStroke(&stroke);

    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 200, 200);
    cairo_t* cr = cairo_create(surface);
    cairo_set_source_rgb(cr, 0.06, 0.06, 0.06);
    cairo_paint(cr);
    {
        xoj::view::SetsquareView view(&setsquare, &page, &zoom);
        view.draw(cr);
    }
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    const auto* pixel = cairo_image_surface_get_data(surface) + 100 * cairo_image_surface_get_stride(surface) + 400;
    const guint32 value = *reinterpret_cast<const guint32*>(pixel);
    EXPECT_GT((value >> 16) & 0xffU, 80U) << "multiplied with the dark page: " << std::hex << value;
    cairo_surface_destroy(surface);
    setsquare.setStroke(nullptr);
}

}  // namespace
