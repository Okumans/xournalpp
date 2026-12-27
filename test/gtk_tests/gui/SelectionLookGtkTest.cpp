/*
 * Xournal++
 *
 * GTK tests: while a selection is pressed, dragged and released, the canvas shows each element once and in one place.
 * The elements are half transparent, so that drawing one twice shows.
 *
 * @license GNU GPLv2 or later
 */

#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "../PageViewTestPeer.h"
#include "../control/ToolFixture.h"
#include "control/tools/EditSelection.h"
#include "gui/scroll/ScrollHandling.h"
#include "model/DocumentWrite.h"

namespace {

using Rgb = std::vector<int>;

class SelectionLookGtk: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
    }
    void TearDown() override {
        if (control) {
            tearDown();
        }
    }

    static void runFor(int milliseconds) {
        const gint64 end = g_get_monotonic_time() + milliseconds * 1000;
        while (g_get_monotonic_time() < end) {
            g_main_context_iteration(nullptr, false);
        }
    }

    Stroke* highlight(double y) {
        auto s = std::make_unique<Stroke>();
        s->setToolType(StrokeTool::HIGHLIGHTER);
        s->setColor(Color(0x7f2060f0U));
        s->setWidth(20);
        s->addPoint(Point(100, y));
        s->addPoint(Point(300, y));
        Stroke* raw = s.get();
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(s)); });
        return raw;
    }

    EditSelection* select(const std::vector<const Element*>& elements) {
        InsertionOrderRef refs;
        for (const Element* e: elements) {
            refs.emplace_back(e, page->getSelectedLayer()->indexOf(e));
        }
        auto selection = SelectionFactory::createFromElementsOnActiveLayer(control.get(), page, view, std::move(refs));
        xournal->setSelection(selection.release());
        return xournal->getSelection();
    }

    /// The colours the canvas shows now at places of the page
    std::vector<Rgb> coloursAt(const std::vector<std::pair<double, double>>& places) const {
        GtkWidget* w = xournal->getWidget();
        const int width = gtk_widget_get_width(w);
        const int height = gtk_widget_get_height(w);
        GtkSnapshot* snapshot = gtk_snapshot_new();
        GTK_WIDGET_GET_CLASS(w)->snapshot(w, snapshot);
        GskRenderNode* node = gtk_snapshot_free_to_node(snapshot);
        GskRenderer* renderer = gsk_cairo_renderer_new();
        EXPECT_TRUE(gsk_renderer_realize_for_display(renderer, gtk_widget_get_display(w), nullptr));
        const graphene_rect_t viewport =
                GRAPHENE_RECT_INIT(0.f, 0.f, static_cast<float>(width), static_cast<float>(height));
        GdkTexture* texture = gsk_renderer_render_texture(renderer, node, &viewport);
        std::vector<uint32_t> pixels(static_cast<size_t>(width) * height);
        gdk_texture_download(texture, reinterpret_cast<guchar*>(pixels.data()), static_cast<gsize>(width) * 4U);
        g_object_unref(texture);
        gsk_render_node_unref(node);
        gsk_renderer_unrealize(renderer);
        g_object_unref(renderer);

        const auto offset = view->getPixelPosition();
        const auto scroll = xournal->getScrollHandling();
        const double left = gtk_adjustment_get_value(scroll->getHorizontal());
        const double top = gtk_adjustment_get_value(scroll->getVertical());
        std::vector<Rgb> out;
        for (const auto& [x, y]: places) {
            const int px = static_cast<int>(offset.x + x - left);
            const int py = static_cast<int>(offset.y + y - top);
            EXPECT_TRUE(px >= 0 && py >= 0 && px < width && py < height) << px << ", " << py;
            const uint32_t p = pixels.at(static_cast<size_t>(py) * width + px);
            out.push_back({static_cast<int>(p >> 16 & 255), static_cast<int>(p >> 8 & 255), static_cast<int>(p & 255)});
        }
        return out;
    }

    static int distance(const Rgb& a, const Rgb& b) {
        int d = 0;
        for (size_t i = 0; i < 3; ++i) {
            d = std::max(d, std::abs(a[i] - b[i]));
        }
        return d;
    }

    /// The canvas for some time, while the render jobs come in: the strokes are there, once, and nothing is left behind
    void expectThroughout(const char* when, const std::vector<std::pair<double, double>>& drawn,
                          const std::vector<std::pair<double, double>>& empty) {
        auto places = drawn;
        places.insert(places.end(), empty.begin(), empty.end());
        for (int frame = 0; frame < 15; ++frame) {
            const auto colours = coloursAt(places);
            for (size_t i = 0; i < places.size(); ++i) {
                // The frame of the selection tints the paper by 42 and a stroke by 12. They are 112 apart, and a stroke
                // drawn twice is 60 darker
                const bool isDrawn = i < drawn.size();
                ASSERT_LE(distance(colours[i], isDrawn ? this->stroke : this->paper), isDrawn ? 25 : 50)
                        << when << ", frame " << frame << ", at " << places[i].first << ", " << places[i].second
                        << ": blue " << colours[i][2] << ", red " << colours[i][0];
            }
            runFor(8);
        }
    }

    Rgb paper, stroke;
};

TEST_F(SelectionLookGtk, aDragShowsEachElementOnceAndInOnePlace) {
    const Element* first = highlight(100);
    const Element* second = highlight(200);
    highlight(300);
    page->firePageChanged();
    runFor(400);
    this->stroke = coloursAt({{200, 100}}).front();
    this->paper = coloursAt({{200, 150}}).front();
    ASSERT_GT(distance(this->stroke, this->paper), 50);

    EditSelection* s = select({first, second});
    runFor(400);
    expectThroughout("selected", {{180, 100}, {180, 200}, {180, 300}}, {{180, 140}, {180, 240}});

    s->mouseDown(CURSOR_SELECTION_MOVE, 200, 150);
    expectThroughout("pressed", {{180, 100}, {180, 200}, {180, 300}}, {{180, 140}, {180, 240}});

    s->mouseMove(200, 170, false, false, false);
    s->mouseMove(200, 190, false, false, false);
    expectThroughout("dragged", {{180, 140}, {180, 240}, {180, 300}}, {{180, 100}, {180, 200}});

    s->mouseUp();
    expectThroughout("released", {{180, 140}, {180, 240}, {180, 300}}, {{180, 100}, {180, 200}});

    s->mouseDown(CURSOR_SELECTION_MOVE, 200, 190);
    s->mouseMove(200, 170, false, false, false);
    ASSERT_TRUE(s->cancelDrag());
    expectThroughout("cancelled", {{180, 140}, {180, 240}, {180, 300}}, {{180, 100}, {180, 200}});

    control->clearSelectionEndText();
    runFor(400);
    expectThroughout("let go", {{180, 140}, {180, 240}, {180, 300}}, {{180, 100}, {180, 200}});
}

TEST_F(SelectionLookGtk, aDragDoesNotDrawThePageAgain) {
    const Element* first = highlight(100);
    const Element* second = highlight(200);
    page->firePageChanged();
    EditSelection* s = select({first, second});
    runFor(400);
    PageViewTestPeer::resetPending(view);
    s->mouseDown(CURSOR_SELECTION_MOVE, 200, 150);
    for (int i = 0; i < 10; ++i) {
        s->mouseMove(200, 150 + i, false, false, false);
        EXPECT_FALSE(PageViewTestPeer::rendersAll(view));
        EXPECT_TRUE(PageViewTestPeer::pending(view).empty());
    }
    s->mouseUp();
}

}  // namespace
