#include <cmath>    // for M_PI
#include <cstdint>  // for uint32_t
#include <memory>   // for unique_ptr

#include <cairo.h>
#include <gtest/gtest.h>

#include "model/Shape.h"
#include "model/ShapeTypes.h"
#include "model/Stroke.h"
#include "model/Text.h"
#include "util/Color.h"
#include "util/raii/CairoWrappers.h"
#include "view/HoverHighlight.h"
#include "view/View.h"

namespace {
struct RenderedHighlight {
    xoj::util::CairoSurfaceSPtr surface;

    int alphaAt(int x, int y) const {
        cairo_surface_flush(surface.get());
        const auto* data = cairo_image_surface_get_data(surface.get());
        const auto* p = reinterpret_cast<const uint32_t*>(data + y * cairo_image_surface_get_stride(surface.get())) + x;
        return int(*p >> 24U);
    }
};

RenderedHighlight renderHighlight(const xoj::view::HoverHighlight& h, int w = 240, int hgt = 240, double zoom = 1.0,
                                  Color color = Color(0x0066ffU)) {
    RenderedHighlight out{
            xoj::util::CairoSurfaceSPtr(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, hgt), xoj::util::adopt)};
    xoj::util::CairoSPtr cr(cairo_create(out.surface.get()), xoj::util::adopt);
    h.paint(cr.get(), zoom, color);
    return out;
}
}  // namespace

TEST(HoverHighlightTest, NullElementReturnsNullptr) {
    EXPECT_EQ(xoj::view::ElementView::createHoverHighlight(nullptr), nullptr);
}

TEST(HoverHighlightTest, NonShapeElementsReturnBoxHoverHighlight) {
    Stroke stroke;
    stroke.setWidth(2.0);
    stroke.addPoint(Point(10, 20));
    stroke.addPoint(Point(80, 90));

    auto h = xoj::view::ElementView::createHoverHighlight(&stroke);
    ASSERT_NE(h, nullptr);
    auto* box = dynamic_cast<xoj::view::BoxHoverHighlight*>(h.get());
    ASSERT_NE(box, nullptr);
    EXPECT_EQ(box->getBox(), stroke.getSelectionBounds());

    Text text;
    text.move(30, 40);
    text.setText("hello");
    auto th = xoj::view::ElementView::createHoverHighlight(&text);
    ASSERT_NE(th, nullptr);
    auto* tbox = dynamic_cast<xoj::view::BoxHoverHighlight*>(th.get());
    ASSERT_NE(tbox, nullptr);
    EXPECT_EQ(tbox->getBox(), text.getSelectionBounds());

    EXPECT_FALSE(h->equals(*th));
    auto h2 = xoj::view::ElementView::createHoverHighlight(&stroke);
    ASSERT_NE(h2, nullptr);
    EXPECT_TRUE(h->equals(*h2));
}

TEST(HoverHighlightTest, DiagonalLineAndArrowUseLinearHighlightWithoutAabbCorners) {
    ShapeStyle style;
    style.width = 2.0;
    style.endHead = ArrowHead::Arrow;
    auto arrow = Shape::makeLinear(ShapeKind::Arrow, {{40, 40}, {200, 200}}, Color(0xff0000U), style);

    auto h = xoj::view::ElementView::createHoverHighlight(arrow.get());
    ASSERT_NE(h, nullptr);
    auto* linear = dynamic_cast<xoj::view::LinearShapeHoverHighlight*>(h.get());
    ASSERT_NE(linear, nullptr);

    const Range b = h->bounds(1.0);
    ASSERT_TRUE(b.isValid());
    EXPECT_LE(b.minX, 40.0);
    EXPECT_LE(b.minY, 40.0);
    EXPECT_GE(b.maxX, 200.0);
    EXPECT_GE(b.maxY, 200.0);

    auto img = renderHighlight(*h, 240, 240, 1.0);
    // Shaft midpoint must have painted halo pixels
    EXPECT_GT(img.alphaAt(120, 120), 0);
    // Endpoint rings around start/end must be visible (offset from exact point by ring radius ~4 px)
    EXPECT_GT(img.alphaAt(44, 40) + img.alphaAt(36, 40), 0);
    EXPECT_GT(img.alphaAt(204, 200) + img.alphaAt(196, 200), 0);
    // Far AABB corners must remain completely untouched (no giant dashed bounding box)
    EXPECT_EQ(img.alphaAt(40, 200), 0);
    EXPECT_EQ(img.alphaAt(200, 40), 0);

    // equals() distinguishes different endpoints
    auto arrow2 = Shape::makeLinear(ShapeKind::Arrow, {{40, 40}, {180, 200}}, Color(0xff0000U), style);
    auto h2 = xoj::view::ElementView::createHoverHighlight(arrow2.get());
    ASSERT_NE(h2, nullptr);
    EXPECT_TRUE(h->equals(*xoj::view::ElementView::createHoverHighlight(arrow.get())));
    EXPECT_FALSE(h->equals(*h2));
}

TEST(HoverHighlightTest, CurvedArrowFollowsCurvedShaft) {
    ShapeStyle style;
    style.width = 2.0;
    style.endHead = ArrowHead::Arrow;
    style.pathMode = PathMode::Curved;
    auto curved = Shape::makeLinear(ShapeKind::Arrow, {{30, 120}, {120, 40}, {210, 120}}, Color(0x0000ffU), style);

    auto h = xoj::view::ElementView::createHoverHighlight(curved.get());
    ASSERT_NE(h, nullptr);
    auto* linear = dynamic_cast<xoj::view::LinearShapeHoverHighlight*>(h.get());
    ASSERT_NE(linear, nullptr);
    EXPECT_GT(linear->getShaft().size(), 3U);

    auto img = renderHighlight(*h, 240, 240, 1.0);
    // Through the curve control point (120, 40)
    EXPECT_GT(img.alphaAt(120, 40), 0);
    // Straight chord midpoint (120, 120) must be empty
    EXPECT_EQ(img.alphaAt(120, 120), 0);
    // Far AABB corners must remain untouched
    EXPECT_EQ(img.alphaAt(30, 40), 0);
    EXPECT_EQ(img.alphaAt(210, 40), 0);
}

TEST(HoverHighlightTest, RotatedClosedShapeHugsSilhouetteWithoutAabbCorners) {
    ShapeStyle style;
    style.width = 2.0;
    auto rect = Shape::makeClosed(ShapeKind::Rectangle, {{120, 120}, 120, 40, M_PI / 4.0}, Color(0x00ff00U), style);

    auto h = xoj::view::ElementView::createHoverHighlight(rect.get());
    ASSERT_NE(h, nullptr);
    auto* closed = dynamic_cast<xoj::view::ClosedShapeHoverHighlight*>(h.get());
    ASSERT_NE(closed, nullptr);
    EXPECT_GE(closed->getOutline().pts.size(), 4U);

    auto img = renderHighlight(*h, 240, 240, 1.0);
    const auto box = rect->getSelectionBounds();
    // Far AABB corners (well outside the rotated slim rectangle) must remain untouched
    EXPECT_EQ(img.alphaAt(int(box.x) + 1, int(box.y) + 1), 0);
    EXPECT_EQ(img.alphaAt(int(box.x + box.width) - 1, int(box.y + box.height) - 1), 0);

    // Center must remain empty (outline only)
    EXPECT_EQ(img.alphaAt(120, 120), 0);

    auto diamond = Shape::makeClosed(ShapeKind::Diamond, {{120, 120}, 100, 100, 0.0}, Color(0x00ff00U), style);
    auto dh = xoj::view::ElementView::createHoverHighlight(diamond.get());
    ASSERT_NE(dh, nullptr);
    ASSERT_NE(dynamic_cast<xoj::view::ClosedShapeHoverHighlight*>(dh.get()), nullptr);
    auto dimg = renderHighlight(*dh, 240, 240, 1.0);
    // Diamond AABB corners must be untouched
    EXPECT_EQ(dimg.alphaAt(70, 70), 0);
    EXPECT_EQ(dimg.alphaAt(170, 170), 0);
    EXPECT_FALSE(h->equals(*dh));
}

TEST(HoverHighlightTest, ZeroOpacityShapeReturnsNullptr) {
    ShapeStyle style;
    style.width = 2.0;
    style.opacity = 0.0;

    auto rect = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 60, 40, 0.0}, Color(0xff0000U), style);
    EXPECT_EQ(xoj::view::ElementView::createHoverHighlight(rect.get()), nullptr);

    auto line = Shape::makeLinear(ShapeKind::Line, {{20, 20}, {100, 100}}, Color(0xff0000U), style);
    EXPECT_EQ(xoj::view::ElementView::createHoverHighlight(line.get()), nullptr);
}
