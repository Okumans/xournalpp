/*
 * Xournal++
 *
 * GTK tests: at a high zoom only what is near the visible area is rendered and copied, and the canvas looks as if all
 * of the page were.
 *
 * Runs at the scale of the display; for HiDPI run it with GDK_BACKEND=x11 GDK_SCALE=2.
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <thread>
#include <vector>

#include "../CanvasPicture.h"
#include "../PageViewTestPeer.h"
#include "../control/ToolFixture.h"
#include "control/PageBackgroundChangeController.h"
#include "control/PdfCache.h"
#include "control/ScrollHandler.h"
#include "control/ToolHandler.h"
#include "control/jobs/RenderJob.h"
#include "control/pages/PageController.h"
#include "control/settings/RecolorParameters.h"
#include "gui/Layout.h"
#include "gui/widgets/XournalWidget.h"
#include "undo/UndoRedoHandler.h"
#include "view/DocumentView.h"
#include "view/RenderPlan.h"

#include "PdfLibraryHold.h"

namespace {
/// 700 % on a screen of 96 dpi
constexpr double HIGH_ZOOM = 7 * 4.0 / 3;

class HighZoomGtkTest: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        drawPdf = [](cairo_t* cr) {
            cairo_set_font_size(cr, 14);
            for (int i = 0; i < 38; ++i) {
                cairo_set_source_rgb(cr, 0.1, i / 40.0, 0.5);
                cairo_move_to(cr, 20, 25 + i * 21);
                cairo_show_text(cr, "Words from one side of the page to the other, for a look at each part of it");
            }
        };
        setUp([](Settings& settings) { settings.setRecolorParameters(RecolorParameters{}); });
        control->getZoomControl()->setZoom100Value(4.0 / 3);
        settle();
    }
    void TearDown() override {
        if (control) {
            tearDown();
        }
    }

    GtkWidget* canvas() const { return xournal->getWidget(); }
    int scale() const { return view->getDpiScaleFactor(); }

    static bool waitFor(const std::function<bool()>& done, int milliseconds = 8000) {
        const gint64 end = g_get_monotonic_time() + milliseconds * 1000;
        while (!done()) {
            if (g_get_monotonic_time() > end) {
                return false;
            }
            if (!g_main_context_iteration(nullptr, false)) {
                g_usleep(500);
            }
        }
        return true;
    }

    /// For what another thread does by itself: no event is handled meanwhile, so the canvas stays as it is
    static bool waitForThread(const std::function<bool()>& done) {
        const gint64 end = g_get_monotonic_time() + 8000 * 1000;
        while (!done()) {
            if (g_get_monotonic_time() > end) {
                return false;
            }
            g_usleep(500);
        }
        return true;
    }

    /// What was requested of the page is rendered by the thread which calls this
    void renderNow() {
        auto* job = new RenderJob(view);
        job->run();
        job->unref();
    }

    /// Everything the canvas needs is rendered
    void settle() {
        EXPECT_TRUE(waitFor([this] {
            canvasPicture(canvas());
            for (const auto& pv: xournal->getViewPages()) {
                if (!PageViewTestPeer::isIdle(pv.get()) || (pv->isVisible() && !isSharp(*pv))) {
                    return false;
                }
            }
            return true;
        }));
        canvasPicture(canvas());
    }
    /// What is visible of the page is rendered at the zoom of the canvas
    bool isSharp(XojPageView& pv) const {
        // The display size of the page is rounded to pixels: the visible part may reach beyond the page
        const Range onPage = pv.getVisiblePart().intersect(Range(0, 0, pv.getWidth(), pv.getHeight()));
        return PageViewTestPeer::bufferZoom(&pv) == xournal->getZoom() &&
               xoj::view::coversArea(PageViewTestPeer::bufferExtent(&pv), onPage);
    }

    void zoomTo(double zoom) {
        control->getZoomControl()->setZoom(zoom);
        settle();
    }
    /// The upper left corner of the canvas at this point of the first page
    void scrollTo(double x, double y) {
        const auto pos = xournal->getViewFor(0)->getPixelPosition();
        const double zoom = xournal->getZoom();
        xournal->getLayout()->scrollAbs(std::floor(pos.x + x * zoom), std::floor(pos.y + y * zoom));
    }

    /// What the canvas has to show of the first page, drawn at once from the document. Outside of the page: 0
    Picture expected() {
        view = xournal->getViewFor(0);
        const auto area = xournal->getLayout()->getVisibleRect();
        const auto pos = view->getPixelPosition();
        const double zoom = xournal->getZoom();
        const int s = scale();
        Picture p{gtk_widget_get_width(canvas()) * s, gtk_widget_get_height(canvas()) * s, {}};
        p.pixels.resize(static_cast<size_t>(p.width) * p.height);
        cairo_surface_t* surface = cairo_image_surface_create_for_data(
                reinterpret_cast<unsigned char*>(p.pixels.data()), CAIRO_FORMAT_ARGB32, p.width, p.height, p.width * 4);
        cairo_surface_set_device_scale(surface, s, s);
        cairo_t* cr = cairo_create(surface);
        cairo_translate(cr, pos.x - area.x, pos.y - area.y);
        cairo_scale(cr, zoom, zoom);
        cairo_rectangle(cr, 0, 0, view->getWidth(), view->getHeight());
        cairo_clip(cr);
        const Document& doc = *control->getDocument();
        PdfCache cache(doc.getPdfDocument(), control->getSettings());
        DocumentView drawing;
        drawing.setPdfCache(&cache);
        drawing.drawPage(view->getPage(), cr, false);
        cairo_destroy(cr);
        cairo_surface_destroy(surface);
        return p;
    }
    /// How many pixels of the page are not as they have to be; the frame of the page is left out. cairo draws the edge
    /// of a slanted line differently by up to 17 at another distance from the origin
    size_t wrongPixels(int tolerance = 17) {
        const Picture want = expected();
        Picture is = canvasPicture(canvas());
        const auto area = xournal->getLayout()->getVisibleRect();
        const auto pos = view->getPixelPosition();
        const int s = scale();
        const auto x0 = static_cast<int>(std::max(0.0, pos.x - area.x + 2) * s);
        const auto y0 = static_cast<int>(std::max(0.0, pos.y - area.y + 2) * s);
        const auto x1 =
                static_cast<int>(std::min<double>(want.width, (pos.x + view->getDisplayWidth() - area.x - 2) * s));
        const auto y1 =
                static_cast<int>(std::min<double>(want.height, (pos.y + view->getDisplayHeight() - area.y - 2) * s));
        EXPECT_GT(x1, x0);
        EXPECT_GT(y1, y0);
        for (int y = 0; y < is.height; ++y) {
            for (int x = 0; x < is.width; ++x) {
                if (x < x0 || x >= x1 || y < y0 || y >= y1) {
                    const auto i = static_cast<size_t>(y) * is.width + x;
                    is.pixels[i] = want.pixels[i];
                }
            }
        }
        return differingPixels(want, is, tolerance);
    }

    void addMarker(double y) {
        auto s = std::make_unique<Stroke>();
        s->setToolType(StrokeTool::HIGHLIGHTER);
        s->setColor(Color(0xffffff00U));
        s->setFill(110);
        s->setWidth(12);
        for (auto [x, dy]: {std::pair{30, 0}, std::pair{500, 40}, std::pair{300, 90}}) {
            s->addPoint(Point(x, y + dy));
        }
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(s)); });
        page->firePageChanged();
    }

    size_t memory() const {
        size_t bytes = 0;
        for (const auto& pv: xournal->getViewPages()) {
            if (pv->hasBuffer()) {
                const auto m = pv->getBufferMemory();
                bytes += m.buffer + m.textures;
            }
        }
        return bytes;
    }
};

TEST_F(HighZoomGtkTest, memoryAndCopiesAreBoundedByTheCanvasAndNotByTheZoom) {
    addMarker(200);
    const double w = gtk_widget_get_width(canvas());
    const double h = gtk_widget_get_height(canvas());
    const double s2 = scale() * scale();
    const double part = std::max(xoj::view::WHOLE_PAGE_PIXELS,
                                 2 * (w + 2 * xoj::view::PART_MARGIN) * (h + 2 * xoj::view::PART_MARGIN) * s2);
    // Whole tiles, around the visible area with its margin
    const double shown =
            (w + 2 * xoj::view::TEXTURE_MARGIN + 2 * 512) * (h + 2 * xoj::view::TEXTURE_MARGIN + 2 * 512) * s2;

    for (double zoom: {4.0 / 3, HIGH_ZOOM}) {
        SCOPED_TRACE(zoom);
        zoomTo(zoom);
        for (const auto& pv: xournal->getViewPages()) {
            pv->clearTextureCache();
        }
        scrollTo(100, 100);
        canvasPicture(canvas());
        EXPECT_LE(gtk_xournal_get_last_snapshot_stats(canvas()).rasterPixels, shown);
        settle();
        const size_t bytes = memory();
        RecordProperty("bytes at zoom " + std::to_string(zoom), std::to_string(bytes));
        EXPECT_LE(bytes, 4 * (part + xoj::view::OVERVIEW_PIXELS + shown));
        EXPECT_LE(xournal->getCache()->getCurrentBytes(), 4 * (part + xoj::view::WHOLE_PAGE_PIXELS));
    }
}

TEST_F(HighZoomGtkTest, everyPlaceOfThePageLooksAsIfItWereRenderedAsAWhole) {
    addStroke(90);
    addStroke(400);
    addMarker(150);
    addMarker(600);
    zoomTo(HIGH_ZOOM);
    for (auto [x, y]: {std::pair{0, 0}, std::pair{40, 60}, std::pair{75, 95}, std::pair{250, 380}, std::pair{460, 640},
                       std::pair{470, 780}}) {
        SCOPED_TRACE(std::to_string(x) + ", " + std::to_string(y));
        scrollTo(x, y);
        settle();
        EXPECT_LE(wrongPixels(), 20U);
    }
    EXPECT_FALSE(xoj::view::coversArea(PageViewTestPeer::bufferExtent(view), Range(0, 0, 595, 842))) << "tests nothing";
}

TEST_F(HighZoomGtkTest, whatIsNotRenderedYetIsSeenCoarselyAndNeverEmpty) {
    edit([&](const DocumentWrite& write) {
        auto s = std::make_unique<Stroke>();
        s->setColor(Color(0xff2040c0U));
        s->setWidth(400);
        s->addPoint(Point(300, 550));
        s->addPoint(Point(300, 842));
        page->getSelectedLayer()->addElement(write, std::move(s));
    });
    page->firePageChanged();
    scrollTo(0, 0);
    zoomTo(HIGH_ZOOM);
    scrollTo(150, 0);
    settle();

    control->getScheduler()->stop();  // The part which is scrolled to is not rendered from here on
    scrollTo(200, 600);
    pump();
    ASSERT_FALSE(isSharp(*view)) << "tests nothing";
    EXPECT_EQ(wrongPixels(), 0U) << "the overview has the colour of the stroke everywhere here";
    // Also where a tool draws over the page
    choose(TOOL_HIGHLIGHTER);
    const double zoom = xournal->getZoom();
    view->onButtonPressEvent(pos(210 * zoom, 610 * zoom));
    const Picture drawing = canvasPicture(canvas());
    const auto middle = drawing.pixels[static_cast<size_t>(drawing.height / 2) * drawing.width + drawing.width / 2];
    EXPECT_EQ(middle & 0xffffffU, 0x2040c0U);
    view->onSequenceCancelEvent(device);
    control->getScheduler()->start();
    settle();
    EXPECT_EQ(wrongPixels(), 0U);
}

TEST_F(HighZoomGtkTest, aStrokeWhichIsFinishedWhileItsPlaceIsNotRenderedStaysVisible) {
    zoomTo(HIGH_ZOOM);
    choose(TOOL_PEN);
    control->getToolHandler()->setSize(TOOL_SIZE_VERY_THICK);
    control->getToolHandler()->setColor(Color(0xffff0000U), false);
    control->getScheduler()->stop();
    scrollTo(200, 500);
    pump();
    canvasPicture(canvas());
    ASSERT_FALSE(isSharp(*view)) << "tests nothing";

    const double zoom = xournal->getZoom();
    auto red = [this] {
        const Picture p = canvasPicture(canvas());
        return std::count_if(p.pixels.begin(), p.pixels.end(), [](uint32_t c) {
            return (c >> 16 & 0xffU) > 200 && (c >> 8 & 0xffU) < 90 && (c & 0xffU) < 90;
        });
    };
    const auto before = red();
    view->onButtonPressEvent(pos(205 * zoom, 505 * zoom));
    view->onMotionNotifyEvent(pos(215 * zoom, 508 * zoom));
    view->onMotionNotifyEvent(pos(235 * zoom, 520 * zoom));
    const auto drawing = red() - before;
    EXPECT_GT(drawing, 500);
    view->onButtonReleaseEvent(pos(235 * zoom, 520 * zoom));
    EXPECT_GT(red() - before, drawing * 8 / 10);
    pump();
    EXPECT_GT(red() - before, drawing * 8 / 10);

    control->getScheduler()->start();
    settle();
    EXPECT_GT(red() - before, drawing * 9 / 10);
    EXPECT_LE(wrongPixels(), 20U);
}

TEST_F(HighZoomGtkTest, aStrokeWhichIsFinishedDuringARenderIsNotLost) {
    zoomTo(HIGH_ZOOM);
    choose(TOOL_PEN);
    control->getToolHandler()->setSize(TOOL_SIZE_VERY_THICK);
    control->getScheduler()->stop();
    page = view->getPage();
    auto& doc = *control->getDocument();
    const auto pdfPage = doc.getPdfPage(0);

    const double zoom = xournal->getZoom();
    const Range visible = view->getVisiblePart();
    const auto end = pos((visible.minX + 40) * zoom, (visible.minY + 30) * zoom);
    view->onButtonPressEvent(pos((visible.minX + 10) * zoom, (visible.minY + 10) * zoom));
    view->onMotionNotifyEvent(end);
    canvasPicture(canvas());

    // Nothing says that the PDF cache has what a job wants now. The canvas may have become larger after the last render
    // (the frame of a new window changes late): the buffer still reaches, so nothing is rendered, but a new target is
    // larger than what is cached. A little scrolling does the same, each time
    const Range rendered = PageViewTestPeer::bufferExtent(view);
    scrollTo(5, 5);
    ASSERT_TRUE(isSharp(*view)) << "the buffer still reaches";
    ASSERT_FALSE(xoj::view::coversArea(rendered, PageViewTestPeer::requestNewTarget(view).part)) << "tests nothing";
    renderNow();

    // The job has read the document, but not shown its render, when the stroke is finished. It is stopped there with
    // the PDF cache: the job has the last hold on it, and lets go of it between the two, for which it needs the
    // library. It must not need the library before: it renders the same target as the job above, no event comes in
    // between
    PageViewTestPeer::requestNewTarget(view);
    const std::weak_ptr<PdfCache> cache = xournal->getCache();
    std::unique_lock hold(doc);  // The job stops at the first look at the document
    std::thread worker([this] { renderNow(); });
    EXPECT_TRUE(waitForThread([&] { return cache.use_count() == 2; }));
    PageViewTestPeer::dropPdfCache(xournal);
    xoj::test::PdfLibraryHold library(pdfPage);
    hold.unlock();
    EXPECT_TRUE(waitForThread([&] { return cache.expired(); }));
    EXPECT_TRUE(library.isHeld()) << "the job has waited for the library with the cache: its part was not cached";

    const size_t before = elementCount();
    view->onButtonReleaseEvent(end);
    EXPECT_EQ(elementCount(), before + 1);
    EXPECT_TRUE(PageViewTestPeer::isRendering(view) && library.isHeld()) << "tests nothing";
    library.release();
    worker.join();
    xournal->recreatePdfCache();
    // The scheduler stands still: no later render brings the stroke back
    pump();
    EXPECT_LE(wrongPixels(), 20U);
    control->getScheduler()->start();
}

TEST_F(HighZoomGtkTest, anEditOutsideOfTheRenderedPartIsSeenInTheOverview) {
    scrollTo(0, 0);
    zoomTo(HIGH_ZOOM);
    ASSERT_FALSE(PageViewTestPeer::bufferExtent(view).contains(300, 700));
    const auto generation = view->getBufferGeneration();
    auto s = std::make_unique<Stroke>();
    s->setColor(Color(0xff2040c0U));
    s->setWidth(300);
    s->addPoint(Point(300, 500));
    s->addPoint(Point(300, 842));
    auto* added = s.get();
    edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(s)); });
    page->fireElementChanged(added);
    ASSERT_TRUE(waitFor([&] { return view->getBufferGeneration() > generation && PageViewTestPeer::isIdle(view); }));
    control->getScheduler()->stop();
    scrollTo(200, 600);
    pump();
    EXPECT_EQ(wrongPixels(), 0U);
    control->getScheduler()->start();
}

TEST_F(HighZoomGtkTest, scrollingZoomingAndEditingInQuickSuccessionEndsWithTheRightPicture) {
    addMarker(100);
    auto* undo = control->getUndoRedoHandler();
    choose(TOOL_PEN);
    unsigned random = 7;
    auto next = [&random](unsigned n) { return (random = random * 1103515245U + 12345U) / 65536U % n; };
    for (int round = 0; round < 4; ++round) {
        SCOPED_TRACE(round);
        for (int i = 0; i < 25; ++i) {
            switch (next(6)) {
                case 0:
                    control->getZoomControl()->setZoom(1 + next(90) / 10.0);
                    break;
                case 1:
                    if (undo->canUndo()) {
                        undo->undo();
                    }
                    break;
                case 2: {
                    const Range v = view->getVisiblePart();
                    if (!v.isValid()) {
                        break;
                    }
                    const double z = xournal->getZoom();
                    view->onButtonPressEvent(pos((v.minX + 1) * z, (v.minY + 1) * z));
                    view->onMotionNotifyEvent(pos((v.minX + 20) * z, (v.minY + 9) * z));
                    view->onButtonReleaseEvent(pos((v.minX + 20) * z, (v.minY + 9) * z));
                    break;
                }
                default:
                    scrollTo(next(400), next(700));
            }
            waitFor([] { return false; }, static_cast<int>(next(12)));
        }
        scrollTo(next(300), next(600));
        settle();
        EXPECT_LE(wrongPixels(), 20U);
    }
}

TEST_F(HighZoomGtkTest, aPageIsDeletedAndADocumentOpenedWhilePagesAreRendered) {
    for (int i = 0; i < 3; ++i) {
        control->getPageBackgroundChangeController()->insertNewPage(1);
    }
    zoomTo(HIGH_ZOOM);
    for (int i = 0; i < 4; ++i) {
        for (size_t p = 0; p < xournal->getViewPages().size(); ++p) {
            control->getScrollHandler()->scrollToPage(p);
            waitFor([] { return false; }, i);
        }
        if (control->getDocument()->getPageCount() > 1) {
            control->getPageController().deletePages(control->getPageController().selectedPages());
        }
    }
    settle();
    scrollTo(100, 400);
    xournal->getViewFor(0)->rerenderPage();
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(pdfPath, false, -1, [](bool) {});
    pump();
    view = xournal->getViewFor(0);
    page = view->getPage();
    zoomTo(HIGH_ZOOM);
    scrollTo(100, 400);
    settle();
    EXPECT_LE(wrongPixels(), 20U);
}

TEST_F(HighZoomGtkTest, theNextPageIsRenderedBeforeItIsScrolledIntoView) {
    control->getPageBackgroundChangeController()->insertNewPage(1);
    zoomTo(HIGH_ZOOM);
    const double left = (gtk_widget_get_height(canvas()) + 100) / xournal->getZoom();
    scrollTo(0, 842 - left);  // The end of the first page is a little below the canvas
    settle();
    auto* second = xournal->getViewFor(1);
    ASSERT_FALSE(second->isVisible());
    EXPECT_TRUE(waitFor([&] { return PageViewTestPeer::bufferZoom(second) == xournal->getZoom(); }));
}

/// The next step of the wheel comes when the page was just rendered for the one before
TEST_F(HighZoomGtkTest, thePreviewOfAZoomStepIsAsSharpAsTheLastRender) {
    zoomTo(HIGH_ZOOM);
    control->getScheduler()->stop();
    const auto fineTiles = [this] {
        std::vector<XojPageView::PageTextureTile> tiles;
        XojPageView::TextureSyncInfo info;
        view->syncAndCollectTextureTiles(xournal->getZoom(), scale(), view->getVisiblePart(), tiles, info);
        return std::count_if(tiles.begin(), tiles.end(), [this](const auto& t) {
            return gdk_texture_get_width(t.texture) > 0.7 * t.width * scale();
        });
    };
    ASSERT_GT(fineTiles(), 0);
    control->getZoomControl()->setZoom(HIGH_ZOOM * 0.9);
    canvasPicture(canvas());
    ASSERT_GT(fineTiles(), 0) << "without a render between the steps";
    renderNow();
    ASSERT_EQ(PageViewTestPeer::bufferZoom(view), xournal->getZoom());

    control->getZoomControl()->setZoom(HIGH_ZOOM * 0.81);
    ASSERT_NE(PageViewTestPeer::bufferZoom(view), xournal->getZoom()) << "tests nothing";
    canvasPicture(canvas());
    EXPECT_GT(fineTiles(), 0) << "only the coarse overview is seen";
    // They are copied once and not in each frame of the zoom gesture
    control->getZoomControl()->setZoom(HIGH_ZOOM * 0.8);
    canvasPicture(canvas());
    EXPECT_EQ(gtk_xournal_get_last_snapshot_stats(canvas()).rasterPixels, 0);
    control->getScheduler()->start();
}

/// Scrolling renders another part of the page while the pointer moves
TEST_F(HighZoomGtkTest, thePointerDoesNotWaitForThePdfAfterScrolling) {
    scrollTo(0, 0);
    zoomTo(HIGH_ZOOM);
    control->getScheduler()->stop();
    pump();
    const auto pdfPage = control->getDocument()->getPdfPage(0);
    ASSERT_TRUE(pdfPage);
    const auto findsLinksWithoutThePdf = [&] {
        xoj::test::PdfLibraryHold library(pdfPage);
        PageViewTestPeer::linkAt(view, pos(300, 300));
        return library.isHeld();
    };
    PageViewTestPeer::linkAt(view, pos(300, 300));
    ASSERT_TRUE(findsLinksWithoutThePdf()) << "the links of the page are known";
    scrollTo(150, 200);
    canvasPicture(canvas());
    ASSERT_FALSE(isSharp(*view)) << "tests nothing";
    EXPECT_TRUE(findsLinksWithoutThePdf());
    control->getScheduler()->start();
}

}  // namespace
