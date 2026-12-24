/*
 * Xournal++
 *
 * GTK tests: finishing a stroke copies only the part of the page buffer it drew on into the textures, and nothing it
 * changed is left out. While it is drawn, the canvas composites tiles only where it is.
 *
 * Runs at the scale of the display; for HiDPI run it with GDK_BACKEND=x11 GDK_SCALE=2.
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "../PageViewTestPeer.h"
#include "../control/ToolFixture.h"
#include "control/ToolHandler.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/widgets/XournalWidget.h"
#include "model/LineStyle.h"
#include "util/safe_casts.h"
#include "view/Repaintable.h"
#include "view/overlays/OverlayView.h"

namespace {

struct Picture {
    int width = 0;
    int height = 0;
    std::vector<uint32_t> pixels;
    bool operator==(const Picture& o) const = default;
};

class StrokeEndRepaintGtkTest: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
    }

    static void runFor(int milliseconds) {
        const gint64 end = g_get_monotonic_time() + milliseconds * 1000;
        while (g_get_monotonic_time() < end) {
            g_main_context_iteration(nullptr, false);
        }
    }

    int scale() const { return view->getDpiScaleFactor(); }

    Picture bufferPicture() const {
        cairo_surface_t* s = PageViewTestPeer::buffer(view);
        cairo_surface_flush(s);
        Picture p{cairo_image_surface_get_width(s), cairo_image_surface_get_height(s), {}};
        p.pixels.resize(static_cast<size_t>(p.width) * p.height);
        for (int y = 0; y < p.height; ++y) {
            std::memcpy(&p.pixels[static_cast<size_t>(y) * p.width],
                        cairo_image_surface_get_data(s) + y * cairo_image_surface_get_stride(s), p.width * 4U);
        }
        return p;
    }

    /// The page as the canvas shows it: the texture tiles put together
    Picture texturePicture(double zoom) const {
        std::vector<XojPageView::PageTextureTile> tiles;
        XojPageView::TextureSyncInfo info;
        EXPECT_TRUE(view->syncAndCollectTextureTiles(zoom, scale(), tiles, info));
        Picture p = bufferPicture();
        std::fill(p.pixels.begin(), p.pixels.end(), 0U);
        for (const auto& t: tiles) {
            const int w = gdk_texture_get_width(t.texture);
            const int h = gdk_texture_get_height(t.texture);
            std::vector<uint32_t> data(static_cast<size_t>(w) * h);
            gdk_texture_download(t.texture, reinterpret_cast<guchar*>(data.data()), w * 4U);
            const int x0 = round_cast<int>(t.x * scale());
            const int y0 = round_cast<int>(t.y * scale());
            for (int y = 0; y < h; ++y) {
                std::memcpy(&p.pixels[static_cast<size_t>(y0 + y) * p.width + x0], &data[static_cast<size_t>(y) * w],
                            w * 4U);
            }
        }
        return p;
    }

    /// A point of the visible part of the page, in fractions of a square in its upper left corner; view pixels
    PositionInputData at(double fx, double fy, double pressure = Point::NO_PRESSURE) const {
        const Range vis = view->getVisiblePart();
        const double side = std::min(vis.getWidth(), vis.getHeight()) * 0.6;
        auto p = pos((vis.minX + 10 + fx * side) * zoom, (vis.minY + 10 + fy * side) * zoom);
        p.pressure = pressure;
        return p;
    }

    void stroke(double pressure = Point::NO_PRESSURE) {
        view->onButtonPressEvent(at(0.2, 0.2, pressure));
        view->onMotionNotifyEvent(at(0.5, 0.35, pressure * 2));
        view->onMotionNotifyEvent(at(0.3, 0.6, pressure));
        view->onMotionNotifyEvent(at(0.55, 0.55, pressure * 3));
        view->onButtonReleaseEvent(at(0.55, 0.55, pressure));
    }

    // Finished text is not drawn here by its view: the change of the document repaints it
    struct Case {
        const char* name;
        ToolType type;
        std::function<void(StrokeEndRepaintGtkTest&)> prepare;
        std::function<void(StrokeEndRepaintGtkTest&)> gesture;
    };

    static std::vector<Case> cases() {
        using T = StrokeEndRepaintGtkTest;
        auto none = [](T&) {};
        auto draw = [](T& t) { t.stroke(); };
        auto thick = [](T& t) { t.control->getToolHandler()->setSize(TOOL_SIZE_VERY_THICK); };
        auto filled = [](T& t) {
            t.control->getToolHandler()->setFillEnabled(true);
            t.control->getToolHandler()->setSize(TOOL_SIZE_THICK);
        };
        auto mode = [](DrawingType m) { return [m](T& t) { t.control->getToolHandler()->setDrawingType(m); }; };
        auto shape = [](ShapeToolKind kind) {
            return [kind](T& t) {
                t.control->getToolHandler()->setShapeKind(kind);
                t.control->getToolHandler()->setSize(TOOL_SIZE_VERY_THICK);
                t.control->getToolHandler()->setFillEnabled(true);
            };
        };
        return {
                {"pen", TOOL_PEN, none, draw},
                {"thick pen", TOOL_PEN, thick, draw},
                {"dot", TOOL_PEN, thick,
                 [](T& t) {
                     t.view->onButtonPressEvent(t.at(0.4, 0.4));
                     t.view->onButtonReleaseEvent(t.at(0.4, 0.4));
                 }},
                {"pressure pen", TOOL_PEN, thick, [](T& t) { t.stroke(1.0); }},
                {"dashed pen", TOOL_PEN,
                 [](T& t) {
                     LineStyle style;
                     style.setDashes({6, 3});
                     t.control->getToolHandler()->setLineStyle(style);
                 },
                 draw},
                {"filled pen", TOOL_PEN, filled, draw},
                {"highlighter", TOOL_HIGHLIGHTER, thick, draw},
                {"filled highlighter", TOOL_HIGHLIGHTER, filled, draw},
                {"shape recognizer", TOOL_PEN, mode(DRAWING_TYPE_SHAPE_RECOGNIZER), draw},
                {"coordinate system", TOOL_PEN, mode(DRAWING_TYPE_COORDINATE_SYSTEM), draw},
                {"filled highlighter coordinate system", TOOL_HIGHLIGHTER,
                 [](T& t) {
                     t.control->getToolHandler()->setDrawingType(DRAWING_TYPE_COORDINATE_SYSTEM);
                     t.control->getToolHandler()->setFillEnabled(true);
                 },
                 draw},
                {"spline", TOOL_PEN, mode(DRAWING_TYPE_SPLINE),
                 [](T& t) {
                     for (auto [x, y]: {std::pair{0.2, 0.2}, std::pair{0.7, 0.3}, std::pair{0.4, 0.7}}) {
                         t.view->onButtonPressEvent(t.at(x, y));
                         t.view->onMotionNotifyEvent(t.at(x + 0.2, y));
                         t.view->onButtonReleaseEvent(t.at(x + 0.2, y));
                     }
                     t.view->onButtonDoublePressEvent(t.at(0.4, 0.7));
                 }},
                {"rectangle", TOOL_SHAPE, shape(ShapeToolKind::Rectangle), draw},
                {"arrow", TOOL_SHAPE, shape(ShapeToolKind::Arrow), draw},
                {"ellipse", TOOL_SHAPE, shape(ShapeToolKind::Ellipse), draw},
                {"vertical space", TOOL_VERTICAL_SPACE, [](T& t) { t.addStroke(150); },
                 [](T& t) {
                     t.view->onButtonPressEvent(t.at(0.0, 0.2));
                     t.view->onMotionNotifyEvent(t.at(0.0, 0.5));
                     t.view->onButtonReleaseEvent(t.at(0.0, 0.5));
                 }},
        };
    }

    double zoom = 1.0;
};

TEST_F(StrokeEndRepaintGtkTest, OnlyTheDrawnPartIsCopiedAndNothingIsLeftOut) {
    for (double z: {0.6, 1.0, 2.5}) {
        for (const Case& c: cases()) {
            SCOPED_TRACE(std::string(c.name) + " at zoom " + std::to_string(z));
            zoom = z;
            setUp();
            control->getSettings()->setStrokeRecognizerMinSize(10);
            // Something under the highlighter
            addStroke(100);
            addStroke(130);
            control->getZoomControl()->setZoom(z);
            choose(c.type);
            c.prepare(*this);
            for (int i = 0; i < 200 && PageViewTestPeer::bufferZoom(view) != z; ++i) {
                runFor(20);
            }
            runFor(200);
            ASSERT_EQ(PageViewTestPeer::bufferZoom(view), z);
            // Nothing else may paint the buffer from here on
            control->getScheduler()->stop();

            texturePicture(z);
            const Picture before = bufferPicture();
            c.gesture(*this);
            const Picture after = bufferPicture();

            EXPECT_NE(before, after) << "the stroke was not drawn on the buffer";
            EXPECT_FALSE(PageViewTestPeer::isBufferFullDirty(view)) << "the whole page would be copied";
            if (!PageViewTestPeer::isBufferFullDirty(view)) {
                const Range rg = PageViewTestPeer::bufferDirtyRange(view);
                EXPECT_TRUE(rg.isValid());
                const Range onPage = rg.intersect(Range(0, 0, view->getWidth(), view->getHeight()));
                EXPECT_LT(onPage.getWidth() * onPage.getHeight(), 0.9 * view->getWidth() * view->getHeight());
                // As syncAndCollectTextureTiles() reads it
                const int s = scale();
                const int x0 = floor_cast<int>(rg.minX * z) * s - 2, y0 = floor_cast<int>(rg.minY * z) * s - 2;
                const int x1 = ceil_cast<int>(rg.maxX * z) * s + 2, y1 = ceil_cast<int>(rg.maxY * z) * s + 2;
                size_t outside = 0;
                for (int y = 0; y < after.height; ++y) {
                    for (int x = 0; x < after.width; ++x) {
                        const size_t i = static_cast<size_t>(y) * after.width + x;
                        outside += before.pixels[i] != after.pixels[i] && (x < x0 || x >= x1 || y < y0 || y >= y1);
                    }
                }
                EXPECT_EQ(outside, 0U) << "changed pixels outside of the reported area";
            }

            const Picture partial = texturePicture(z);
            view->clearTextureCache();
            const Picture full = texturePicture(z);
            EXPECT_EQ(partial, full);
            EXPECT_EQ(full, after);

            control->getScheduler()->start();
            tearDown();
        }
    }
}

/// The canvas as it is shown, in device pixels
Picture canvasPicture(GtkWidget* w) {
    const int scale = std::max(1, gtk_widget_get_scale_factor(w));
    const int width = gtk_widget_get_width(w) * scale;
    const int height = gtk_widget_get_height(w) * scale;
    GtkSnapshot* snapshot = gtk_snapshot_new();
    gtk_snapshot_scale(snapshot, static_cast<float>(scale), static_cast<float>(scale));
    GTK_WIDGET_GET_CLASS(w)->snapshot(w, snapshot);
    GskRenderNode* node = gtk_snapshot_free_to_node(snapshot);
    GskRenderer* renderer = gsk_cairo_renderer_new();
    EXPECT_TRUE(gsk_renderer_realize_for_display(renderer, gtk_widget_get_display(w), nullptr));
    const graphene_rect_t viewport =
            GRAPHENE_RECT_INIT(0.f, 0.f, static_cast<float>(width), static_cast<float>(height));
    GdkTexture* texture = gsk_renderer_render_texture(renderer, node, &viewport);
    Picture p{width, height, std::vector<uint32_t>(static_cast<size_t>(width) * height)};
    gdk_texture_download(texture, reinterpret_cast<guchar*>(p.pixels.data()), width * 4U);
    g_object_unref(texture);
    gsk_render_node_unref(node);
    gsk_renderer_unrealize(renderer);
    g_object_unref(renderer);
    return p;
}

/// Pixels where a colour channel differs by more than rounding
size_t differingPixels(const Picture& a, const Picture& b) {
    size_t n = 0;
    for (size_t i = 0; i < std::min(a.pixels.size(), b.pixels.size()); ++i) {
        for (int shift = 0; shift < 32; shift += 8) {
            const int ca = static_cast<int>((a.pixels[i] >> shift) & 0xffU);
            const int cb = static_cast<int>((b.pixels[i] >> shift) & 0xffU);
            if (std::abs(ca - cb) > 2) {
                ++n;
                break;
            }
        }
    }
    return n;
}

/// Draws nothing and does not say where: while a page has one, its tiles cover all of it
struct UnboundedView: public xoj::view::OverlayView {
    using xoj::view::OverlayView::OverlayView;
    void draw(cairo_t*) const override {}
    bool isViewOf(const OverlayBase*) const override { return false; }
};

TEST_F(StrokeEndRepaintGtkTest, OverlayTilesCoverOnlyTheStrokeAndLookLikeTilesOverTheWholePage) {
    for (double z: {1.0, 2.5}) {
        for (const Case& c: cases()) {
            // The strokes drawn freehand: their view says where it draws
            const std::string name = c.name;
            if (name != "pen" && name != "dashed pen" && name != "pressure pen" && name != "filled pen" &&
                name != "highlighter" && name != "filled highlighter") {
                continue;
            }
            SCOPED_TRACE(name + " at zoom " + std::to_string(z));
            zoom = z;
            setUp();
            addStroke(100);
            addStroke(130);
            control->getZoomControl()->setZoom(z);
            choose(c.type);
            c.prepare(*this);
            for (int i = 0; i < 200 && PageViewTestPeer::bufferZoom(view) != z; ++i) {
                runFor(20);
            }
            runFor(300);
            GtkWidget* canvas = xournal->getWidget();
            const Picture before = canvasPicture(canvas);

            const double pressure = name == "pressure pen" ? 1.0 : Point::NO_PRESSURE;
            view->onButtonPressEvent(at(0.2, 0.2, pressure));
            canvasPicture(canvas);
            const auto penDown = gtk_xournal_get_last_snapshot_stats(canvas);
            EXPECT_GT(penDown.overlayTilesCached, 0U);
            EXPECT_LE(penDown.overlayTilesCached, 9U) << "tiles beyond the first point of the stroke";

            // A frame after each movement, so that the tiles are updated piece by piece
            for (auto [x, y]: {std::pair{0.5, 0.35}, std::pair{0.3, 0.6}, std::pair{0.9, 0.55}, std::pair{0.55, 0.9}}) {
                view->onMotionNotifyEvent(at(x, y, pressure * 2));
                canvasPicture(canvas);
            }
            const Picture drawing = canvasPicture(canvas);
            const auto few = gtk_xournal_get_last_snapshot_stats(canvas).overlayTilesCached;

            auto blank = std::make_unique<UnboundedView>(view);
            auto* blankPtr = blank.get();
            view->addOverlayView(std::move(blank));
            gtk_xournal_repaint(canvas);
            const Picture whole = canvasPicture(canvas);
            EXPECT_LT(few, gtk_xournal_get_last_snapshot_stats(canvas).overlayTilesCached);
            view->deleteOverlayView(blankPtr, Range());

            EXPECT_GT(differingPixels(before, drawing), 0U);
            EXPECT_EQ(differingPixels(drawing, whole), 0U);

            view->onButtonReleaseEvent(at(0.55, 0.9, pressure));
            canvasPicture(canvas);
            EXPECT_EQ(gtk_xournal_get_last_snapshot_stats(canvas).overlayTilesCached, 0U);
            tearDown();
        }
    }
}

}  // namespace
