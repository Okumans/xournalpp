/*
 * Xournal++
 *
 * The canvas may still hold a recording painted from a page buffer that a render job replaces
 *
 * @license GNU GPLv2 or later
 */

#include <atomic>
#include <memory>
#include <thread>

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

// A recording painted from a buffer stays linked to it until the canvas is done with the frame, and cairo does not
// lock that link against the destruction of the buffer on another thread
TEST_F(PageBufferReleaseGtkTest, aReplacedBufferThatWasPaintedIsReleasedByTheUiThread) {
    ASSERT_TRUE(waitFor([this]() { return PageViewTestPeer::buffer(pageView()) != nullptr; }));

    static const cairo_user_data_key_t KEY{};
    struct Release {
        std::atomic<bool> done{false};
        std::thread::id by;
    };
    const auto release = std::make_shared<Release>();  // the buffer may be destroyed after a failed test
    cairo_surface_t* painted = PageViewTestPeer::buffer(pageView());
    cairo_surface_set_user_data(painted, &KEY, new std::shared_ptr<Release>(release), [](void* data) {
        const std::unique_ptr<std::shared_ptr<Release>> r(static_cast<std::shared_ptr<Release>*>(data));
        (*r)->by = std::this_thread::get_id();
        (*r)->done = true;
    });
    xoj::util::CairoSurfaceSPtr recording{cairo_recording_surface_create(CAIRO_CONTENT_COLOR_ALPHA, nullptr),
                                          xoj::util::adopt};
    {
        xoj::util::CairoSPtr cr{cairo_create(recording.get()), xoj::util::adopt};
        pageView()->paintPage(cr.get(), nullptr);
    }

    pageView()->rerenderPage();
    ASSERT_TRUE(waitFor([&release]() { return release->done.load(); }));
    EXPECT_EQ(release->by, std::this_thread::get_id());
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
