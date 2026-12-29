/*
 * Xournal++
 *
 * GTK tests: each view drawn over a page says where it draws. Nothing is painted outside, so the canvas composites its
 * tiles only there and no trace of the view is left on the screen.
 *
 * @license GNU GPLv2 or later
 */

#include <functional>
#include <set>
#include <string>
#include <typeinfo>
#include <utility>
#include <vector>

#include "../CanvasPicture.h"
#include "../PageViewTestPeer.h"
#include "../TextEditorTestPeer.h"
#include "../WholePageView.h"
#include "../control/ToolFixture.h"
#include "control/ToolHandler.h"
#include "control/align/AlignController.h"
#include "control/jobs/XournalScheduler.h"
#include "control/tools/EditSelection.h"
#include "gui/widgets/XournalWidget.h"
#include "model/Link.h"
#include "model/Text.h"
#include "util/Matrix.h"
#include "util/Util.h"
#include "util/raii/CairoWrappers.h"
#include "view/Repaintable.h"

namespace {

using Step = std::function<void()>;

class OverlayBoundsGtkTest: public ::testing::TestWithParam<double>, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
        zoom = GetParam();
        control->getZoomControl()->setZoom(zoom);
        for (int i = 0; i < 200 && PageViewTestPeer::bufferZoom(view) != zoom; ++i) {
            runFor(20);
        }
        runFor(200);
        ASSERT_EQ(PageViewTestPeer::bufferZoom(view), zoom);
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

    /// Waits until the page is painted in the background and the canvas has got it
    void waitForPage() {
        auto* scheduler = control->getScheduler();
        while (scheduler->existsSource(view, JOB_TYPE_RENDER, JOB_PRIORITY_URGENT)) {
            g_main_context_iteration(nullptr, false);
        }
        scheduler->finishTask();
        // The job has asked the window thread to paint the result: this comes after it in the same queue
        bool painted = false;
        Util::execInUiThread([&painted]() { painted = true; });
        while (!painted) {
            g_main_context_iteration(nullptr, true);
        }
    }

    /// A position given in page coordinates
    PositionInputData at(double x, double y, GdkModifierType state = GdkModifierType(0)) const {
        return pos(x * zoom, y * zoom, state);
    }
    void press(double x, double y) { view->onButtonPressEvent(at(x, y)); }
    void move(double x, double y, GdkModifierType state = GDK_BUTTON1_MASK) {
        view->onMotionNotifyEvent(at(x, y, state));
    }
    void release(double x, double y) { view->onButtonReleaseEvent(at(x, y)); }

    /// What this view paints, also beyond the page, and how much of it lies outside of what it says
    void checkView(const xoj::view::OverlayView& v) {
        constexpr double MARGIN = 60;  // page units
        const int w = static_cast<int>((view->getWidth() + 2 * MARGIN) * zoom);
        const int h = static_cast<int>((view->getHeight() + 2 * MARGIN) * zoom);
        xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h), xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
        cairo_scale(cr.get(), zoom, zoom);
        cairo_translate(cr.get(), MARGIN, MARGIN);
        v.draw(cr.get());
        cairo_surface_flush(surface.get());

        const Range bounds = v.getOverlayBounds();
        const unsigned char* data = cairo_image_surface_get_data(surface.get());
        const int stride = cairo_image_surface_get_stride(surface.get());
        size_t painted = 0, outside = 0;
        Range ink;
        for (int y = 0; y < h; ++y) {
            const auto* row = reinterpret_cast<const uint32_t*>(data + y * stride);
            for (int x = 0; x < w; ++x) {
                if (row[x] == 0) {
                    continue;
                }
                ++painted;
                const double px = x / zoom - MARGIN, py = y / zoom - MARGIN;
                ink.addPoint(px, py);
                // The pixel touches the bounds
                outside += !bounds.isValid() || px + 1 / zoom < bounds.minX || px > bounds.maxX ||
                           py + 1 / zoom < bounds.minY || py > bounds.maxY;
            }
        }
        const std::string what = typeid(v).name();
        EXPECT_EQ(outside, 0U) << what << " painted [" << ink.minX << ", " << ink.minY << "; " << ink.maxX << ", "
                               << ink.maxY << "], says [" << bounds.minX << ", " << bounds.minY << "; " << bounds.maxX
                               << ", " << bounds.maxY << "]";
        EXPECT_LT(bounds.getWidth() * bounds.getHeight(), 0.6 * view->getWidth() * view->getHeight())
                << what << " says the whole page";
        if (painted) {
            seen.insert(what);
        }
    }

    /// Runs the steps; after each one, every view keeps to its bounds and the canvas looks as if it was composed anew.
    /// The tolerance is for each colour channel, see differingPixels()
    void run(const std::vector<Step>& steps, const char* viewClass, int tolerance = 2) {
        compareSteps(steps, tolerance);
        bool painted = false;
        for (const std::string& name: seen) {
            painted = painted || name.find(viewClass) != std::string::npos;
        }
        EXPECT_TRUE(painted) << "no " << viewClass << " painted anything";
    }
    void compareSteps(const std::vector<Step>& steps, int tolerance) {
        GtkWidget* canvas = xournal->getWidget();
        waitForPage();
        canvasPicture(canvas);
        const auto paintings = [this] { return control->getScheduler()->getRenderJobsEnqueuedCount(); };
        int i = 0;
        for (const Step& step: steps) {
            SCOPED_TRACE("step " + std::to_string(i++));
            const auto before = paintings();
            step();
            // The page itself is painted anew, for example without the elements which the view draws in their place:
            // that must not happen between the two pictures. Else there is no wait, since a frame which is painted
            // meanwhile can hide what this looks for.
            if (paintings() != before) {
                waitForPage();
            }
            const Picture pieces = canvasPicture(canvas);
            auto whole = std::make_unique<WholePageView>(view);
            auto* wholePtr = whole.get();
            view->addOverlayView(std::move(whole));
            gtk_xournal_repaint(canvas);
            const Picture anew = canvasPicture(canvas);
            view->deleteOverlayView(wholePtr, Range());
            EXPECT_EQ(differingPixels(pieces, anew, tolerance), 0U) << "traces on the screen";
            for (const auto* v: PageViewTestPeer::overlayViews(view)) {
                checkView(*v);
            }
        }
    }

    /// Press, the motions, release
    std::vector<Step> drag(std::vector<std::pair<double, double>> path, bool released = true) {
        std::vector<Step> steps{[this, p = path.front()] { press(p.first, p.second); }};
        for (size_t i = 1; i < path.size(); ++i) {
            steps.emplace_back([this, p = path[i]] { move(p.first, p.second); });
        }
        if (released) {
            steps.emplace_back([this, p = path.back()] { release(p.first, p.second); });
        }
        return steps;
    }

    double zoom = 1;
    std::set<std::string> seen;
};

TEST_P(OverlayBoundsGtkTest, aLineWithAFilledHighlighter) {
    addStroke(130);
    choose(TOOL_HIGHLIGHTER);
    control->getToolHandler()->setFillEnabled(true);
    control->getToolHandler()->setSize(TOOL_SIZE_VERY_THICK);
    control->getToolHandler()->setDrawingType(DRAWING_TYPE_COORDINATE_SYSTEM);
    run(drag({{80, 80}, {180, 170}, {130, 120}, {60, 160}}), "ShapeToolView");
}

TEST_P(OverlayBoundsGtkTest, aSpline) {
    choose(TOOL_PEN);
    control->getToolHandler()->setSize(TOOL_SIZE_VERY_THICK);
    control->getToolHandler()->setDrawingType(DRAWING_TYPE_SPLINE);
    std::vector<Step> steps;
    for (auto [x, y]: {std::pair{80., 90.}, std::pair{170., 110.}, std::pair{110., 180.}}) {
        for (const Step& s: drag({{x, y}, {x + 40, y - 30}})) {
            steps.push_back(s);
        }
    }
    steps.emplace_back([this] { move(81, 91, GdkModifierType(0)); });  // closes the spline
    steps.emplace_back([this] { move(200, 200, GdkModifierType(0)); });
    // Its thin circles are painted without a mask: cairo rounds their edges by where it is clipped
    run(steps, "SplineToolView", 20);
}

TEST_P(OverlayBoundsGtkTest, anArrowOfTheShapeToolBesideARectangle) {
    choose(TOOL_SHAPE);
    control->getToolHandler()->setShapeKind(ShapeToolKind::Rectangle);
    for (const Step& s: drag({{150, 80}, {220, 160}})) {
        s();
    }
    control->getToolHandler()->setShapeKind(ShapeToolKind::Arrow);
    control->getToolHandler()->setSize(TOOL_SIZE_VERY_THICK);
    // To the edge of the rectangle, which lights up, and away again
    run(drag({{60, 200}, {150, 120}, {80, 140}}), "ShapePreviewView");
}

TEST_P(OverlayBoundsGtkTest, verticalSpace) {
    addStroke(130);
    addStroke(160);
    edit([&](const DocumentWrite& write) {
        auto over = std::make_unique<Stroke>();  // beyond the left edge of the page
        over->setWidth(8);
        over->addPoint(Point(-20, 180));
        over->addPoint(Point(40, 190));
        page->getSelectedLayer()->addElement(write, std::move(over));
    });
    page->firePageChanged();
    waitForPage();
    choose(TOOL_VERTICAL_SPACE);
    run(drag({{100, 110}, {100, 150}, {100, 60}}), "VerticalToolView");
}

TEST_P(OverlayBoundsGtkTest, theLaserPointer) {
    choose(TOOL_LASER_POINTER_PEN);
    auto steps = drag({{80, 80}, {150, 100}, {100, 140}});
    for (const Step& s: drag({{170, 160}, {200, 190}}, false)) {
        steps.push_back(s);
    }
    // A freehand stroke paints its last point again each time, which darkens the antialiased edge of a dot. What is
    // left over from an earlier step, or missing, differs much more
    run(steps, "LaserPointerView", 70);
}

TEST_P(OverlayBoundsGtkTest, anImageSpace) {
    choose(TOOL_IMAGE);
    run(drag({{80, 80}, {200, 180}, {60, 50}, {120, 90}}, false), "ImageSizeSelectionView");
}

TEST_P(OverlayBoundsGtkTest, textBeingWritten) {
    choose(TOOL_TEXT);
    run({[this] { view->startText(80, 100); },
         [this] { TextEditorTestPeer::commitString(view->getTextEditor(), "Some words"); },
         [this] { TextEditorTestPeer::commitString(view->getTextEditor(), "\nand more"); },
         [this] { TextEditorTestPeer::backspace(view->getTextEditor()); }},
        "TextEditionView");
}

TEST_P(OverlayBoundsGtkTest, smallAndTurnedTextBeingWritten) {
    edit([&](const DocumentWrite& write) {
        auto text = std::make_unique<Text>();
        text->setText("Turned small words");
        text->setTransformation(xoj::util::Matrix::TRANSLATION(100, 120).rotate(0.7).scale(0.4, 0.4));
        page->getSelectedLayer()->addElement(write, std::move(text));
    });
    page->firePageChanged();
    waitForPage();
    choose(TOOL_TEXT);
    view->startText(105, 127);
    ASSERT_NE(view->getTextEditor()->getTextElement()->getTransformation().yx, 0) << "a new text";
    view->endText();
    run({[this] { view->startText(105, 127); },
         [this] { TextEditorTestPeer::commitString(view->getTextEditor(), "x"); },
         [this] { TextEditorTestPeer::commitString(view->getTextEditor(), " and much longer"); },
         [this] { TextEditorTestPeer::backspace(view->getTextEditor()); }},
        "TextEditionView");
}

TEST_P(OverlayBoundsGtkTest, searchResults) {
    edit([&](const DocumentWrite& write) {
        auto text = std::make_unique<Text>();
        text->setText("needle and needle");
        text->move(80, 100);
        page->getSelectedLayer()->addElement(write, std::move(text));
    });
    page->firePageChanged();
    waitForPage();
    size_t n = 0;
    XojPdfRectangle first{};
    run({[&] { ASSERT_TRUE(view->searchTextOnPage("needle", 1, &n, &first)); },
         [&] { view->searchTextOnPage("needle", 2, &n, &first); }},
        "SearchResultView");
    // Nothing found: nothing is drawn
    view->searchTextOnPage("haystack", 1, &n, &first);
    for (const auto* v: PageViewTestPeer::overlayViews(view)) {
        EXPECT_FALSE(v->getOverlayBounds().isValid());
    }
    canvasPicture(xournal->getWidget());
}

TEST_P(OverlayBoundsGtkTest, aHoveredLink) {
    edit([&](const DocumentWrite& write) {
        auto link = std::make_unique<Link>();
        link->setText("A link");
        link->move(80, 100);
        page->getSelectedLayer()->addElement(write, std::move(link));
    });
    page->firePageChanged();
    waitForPage();
    choose(TOOL_LINK);
    run({[this] { move(90, 105, GdkModifierType(0)); }}, "LinkHighlightView");
    move(250, 250, GdkModifierType(0));  // the pointer leaves it
    canvasPicture(xournal->getWidget());
}

/// The selection is no overlay view, but the canvas asks it in the same way. The pin reaches out of its frame
TEST_P(OverlayBoundsGtkTest, theChosenObjectOfASelection) {
    addStroke(60);
    addStroke(160);
    edit([&](const DocumentWrite& write) {
        auto dot = std::make_unique<Stroke>();  // at the top of the page: its pin is below
        dot->setWidth(2);
        dot->addPoint(Point(250, 2));
        dot->addPoint(Point(251, 2));
        page->getSelectedLayer()->addElement(write, std::move(dot));
    });
    page->firePageChanged();
    choose(TOOL_SMART_SELECT);
    control->selectAllOnPage();
    runFor(100);
    const auto next = [this] {
        const auto before = xournal->getSelection()->getPinned();
        control->getAlignController().chooseNext();
        const auto after = xournal->getSelection()->getPinned();
        EXPECT_NE(before.has_value() ? before->y : -1, after.has_value() ? after->y : -1);
    };
    EditSelection* sel = xournal->getSelection();
    ASSERT_NE(sel, nullptr);
    const auto r = sel->getRect();
    compareSteps(
            {next, next, next, next, next, [&] { sel->mouseDown(CURSOR_SELECTION_MOVE, 100, 60); },
             [&] { sel->mouseMove(120, 90, true, false); }, [&] { sel->mouseMove(60, 40, true, false); },
             [&] { sel->mouseUp(); }, [&] { sel->mouseDown(CURSOR_SELECTION_ROTATE, r.x + r.width / 2, r.y - 20); },
             [&] { sel->mouseMove(r.x + r.width, r.y, true, false); }, [&] { sel->mouseUp(); }, next, next, next},
            2);
}

INSTANTIATE_TEST_SUITE_P(Zooms, OverlayBoundsGtkTest, ::testing::Values(1.0, 2.5),
                         [](const auto& info) { return info.param == 1.0 ? "zoom1" : "zoom2_5"; });

}  // namespace
