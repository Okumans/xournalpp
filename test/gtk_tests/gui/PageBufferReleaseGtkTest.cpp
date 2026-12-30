/*
 * Xournal++
 *
 * What the canvas keeps of a page buffer, and when the buffers are released
 *
 * @license GNU GPLv2 or later
 */

#include <cstdint>
#include <utility>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../PageViewTestPeer.h"
#include "gui/XournalView.h"
#include "util/raii/CairoWrappers.h"

#include "SidebarGtkFixture.h"

namespace {
using namespace xoj::sidebar_test;

class PageBufferReleaseGtkTest: public SidebarGtkFixture {
protected:
    XojPageView* pageView() { return window->getXournal()->getViewFor(0); }
};

// The overlays are composed in a recording. One which is linked to the page buffer makes cairo copy the whole buffer at
// its next change or flush, in every frame, and the buffer must not be destroyed on another thread meanwhile
TEST_F(PageBufferReleaseGtkTest, whatTheCanvasRecordsIsNotLinkedToTheBuffer) {
    constexpr int X = 40;
    constexpr int Y = 30;
    xoj::util::CairoSurfaceSPtr recording;
    uint32_t before = 0;
    // A render job may still replace the buffer: it has to be the painted one which is changed
    ASSERT_TRUE(waitFor([&]() { return PageViewTestPeer::bufferZoom(pageView()) == pageView()->getZoom(); }));
    runMainLoop(300);
    ASSERT_TRUE(waitFor([&]() {
        cairo_surface_t* painted = PageViewTestPeer::buffer(pageView());
        const xoj::util::CairoSurfaceSPtr reference{painted, xoj::util::ref};
        recording.reset(cairo_recording_surface_create(CAIRO_CONTENT_COLOR_ALPHA, nullptr), xoj::util::adopt);
        {
            xoj::util::CairoSPtr cr{cairo_create(recording.get()), xoj::util::adopt};
            pageView()->paintPage(cr.get(), nullptr);
        }
        if (PageViewTestPeer::buffer(pageView()) != painted) {
            return false;
        }
        const auto hold = PageViewTestPeer::holdDrawing(pageView());
        // Behind the back of cairo: whoever is linked to the buffer reads this
        auto* pixel = reinterpret_cast<uint32_t*>(cairo_image_surface_get_data(painted) +
                                                  Y * cairo_image_surface_get_stride(painted)) +
                      X;
        before = std::exchange(*pixel, 0xff123456U);
        return true;
    }));
    ASSERT_NE(before, 0xff123456U);
    const int scale = pageView()->getDpiScaleFactor();
    xoj::util::CairoSurfaceSPtr shown{cairo_image_surface_create(CAIRO_FORMAT_ARGB32, X + 1, Y + 1), xoj::util::adopt};
    {
        xoj::util::CairoSPtr cr{cairo_create(shown.get()), xoj::util::adopt};
        cairo_scale(cr.get(), scale, scale);
        cairo_set_source_surface(cr.get(), recording.get(), 0, 0);
        cairo_paint(cr.get());
    }
    cairo_surface_flush(shown.get());
    EXPECT_EQ(reinterpret_cast<const uint32_t*>(cairo_image_surface_get_data(shown.get()) +
                                                Y * cairo_image_surface_get_stride(shown.get()))[X],
              before);
}

TEST_F(PageBufferReleaseGtkTest, pagesOverTheBudgetAreReleasedAndNotPreloaded) {
    makePages(8);
    auto* xournal = window->getXournal();
    auto loaded = [xournal](size_t page) { return xournal->getViewFor(page)->hasBuffer(); };
    ASSERT_TRUE(waitFor([&]() { return loaded(0) && loaded(3); }));  // within the budget, neighbours are preloaded
    ASSERT_FALSE(xournal->getViewFor(3)->isVisible());

    xournal->setPageBufferBudget(0);
    control->getScrollHandler()->jumpToPage(1);
    runMainLoop(600);  // past the delay of the preload
    EXPECT_TRUE(loaded(1));
    // A page which is being drawn keeps its buffer until the next regular cleanup, 5 s apart
    auto onlyWhatIsNeeded = [&] {
        for (size_t i = 0; i < 8; i++) {
            if (loaded(i) != (xournal->getViewFor(i)->isVisible() || i == xournal->getCurrentPage())) {
                return false;
            }
        }
        return true;
    };
    EXPECT_TRUE(waitFor(onlyWhatIsNeeded, 12));

    xournal->setPageBufferBudget(xoj::gui::PAGE_BUFFER_BUDGET);
    control->getScrollHandler()->jumpToPage(2);
    EXPECT_TRUE(waitFor([&]() { return loaded(0) && loaded(5); }));
}

}  // namespace
