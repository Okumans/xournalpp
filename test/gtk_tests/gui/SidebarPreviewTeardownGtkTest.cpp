/*
 * Xournal++
 *
 * Sidebar miniatures whose pictures are replaced or destroyed while their preview jobs run. The first tests are stress
 * tests: they catch a fault in some runs only.
 *
 * @license GNU GPLv2 or later
 */

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <thread>
#include <utility>

#include <cairo.h>
#include <gtk/gtk.h>

#include "gui/sidebar/previews/base/SidebarPreviewBaseEntry.h"
#include "gui/sidebar/previews/layer/SidebarPreviewLayerEntry.h"
#include "gui/sidebar/previews/layer/SidebarPreviewLayers.h"
#include "gui/sidebar/previews/page/SidebarPreviewPages.h"
#include "model/DocumentChangeType.h"
#include "model/DocumentWrite.h"
#include "model/Point.h"
#include "model/Stroke.h"
#include "util/Color.h"

#include "SidebarGtkFixture.h"

namespace {
using namespace xoj::sidebar_test;

uint32_t centreOf(cairo_surface_t* surface) {
    cairo_surface_flush(surface);
    const auto* line = cairo_image_surface_get_data(surface) +
                       (cairo_image_surface_get_height(surface) / 2) * cairo_image_surface_get_stride(surface);
    return reinterpret_cast<const uint32_t*>(line)[cairo_image_surface_get_width(surface) / 2] & 0xffffffU;
}

class SidebarPreviewTeardownGtkTest: public SidebarGtkFixture {
protected:
    static constexpr int ROUNDS = 100;

    /// Asks for new miniatures and destroys them while the jobs are on their way to the worker
    void destroyWhileRendering(const std::function<void()>& rebuild) {
        for (int i = 0; i < ROUNDS; ++i) {
            control->firePageChanged(0);
            // From "still queued" to "already running", with "just taken off the queue" between
            g_usleep(static_cast<gulong>(i % 10) * 20);
            rebuild();
            runMainLoop(5);
        }
    }
};

TEST_F(SidebarPreviewTeardownGtkTest, layerRows) {
    showTab(LAYERS_TAB);
    destroyWhileRendering([this]() { layers()->fireRebuildLayerMenu(); });
}

TEST_F(SidebarPreviewTeardownGtkTest, pageCards) {
    showTab(PAGES_TAB);
    destroyWhileRendering([this]() { control->fireDocumentChanged(DOCUMENT_CHANGE_COMPLETE); });
}

/// Notes where a job asks the entry about itself
class ProbeEntry: public SidebarPreviewBaseEntry {
public:
    using SidebarPreviewBaseEntry::SidebarPreviewBaseEntry;

    PreviewRenderType getRenderType() const override {
        note();
        return RENDER_TYPE_PAGE_PREVIEW;
    }
    Layer::Index getLayer() const override {
        note();
        return 0;
    }

    mutable std::atomic<int> callsFromOtherThreads{0};

private:
    void note() const {
        if (std::this_thread::get_id() != this->owner) {
            ++this->callsFromOtherThreads;
        }
    }
    const std::thread::id owner = std::this_thread::get_id();
};

// GTK's render node of a shown miniature stays linked to its surface, and cairo does not lock that link
TEST_F(SidebarPreviewTeardownGtkTest, aReplacedPictureIsReleasedByTheUiThread) {
    SidebarPreviewPages sidebarPages(control.get());
    ProbeEntry entry(&sidebarPages, control->getDocument()->getPage(0));
    control->getScheduler()->addRepaintSidebar(&entry);
    ASSERT_TRUE(waitFor([&entry]() { return static_cast<bool>(entry.getMiniature().surface); }));

    static const cairo_user_data_key_t KEY{};
    struct Release {
        std::atomic<bool> done{false};
        std::thread::id by;
    } release;
    cairo_surface_set_user_data(entry.getMiniature().surface.get(), &KEY, &release, [](void* data) {
        auto* r = static_cast<Release*>(data);
        r->by = std::this_thread::get_id();
        r->done = true;
    });
    control->getScheduler()->addRepaintSidebar(&entry);
    ASSERT_TRUE(waitFor([&release]() { return release.done.load(); }));
    EXPECT_EQ(release.by, std::this_thread::get_id());
}

// The entry may go away while its job runs
TEST_F(SidebarPreviewTeardownGtkTest, jobsAskTheEntryOnTheUiThreadOnly) {
    SidebarPreviewPages sidebarPages(control.get());
    ProbeEntry entry(&sidebarPages, control->getDocument()->getPage(0));
    control->getScheduler()->addRepaintSidebar(&entry);
    ASSERT_TRUE(waitFor([&entry]() { return static_cast<bool>(entry.getMiniature().surface); }));
    EXPECT_EQ(entry.callsFromOtherThreads, 0);
}

// The job of a row can run after its layer has been deleted and before the row is rebuilt
TEST_F(SidebarPreviewTeardownGtkTest, theJobOfADeletedLayerLeavesTheMiniatureAlone) {
    showTab(LAYERS_TAB);
    layers()->addNewLayer(false);
    runMainLoop();

    const PageRef page = control->getDocument()->getPage(0);
    Layer* top = page->getSelectedLayer();
    auto stroke = std::make_unique<Stroke>();
    Stroke* drawn = stroke.get();
    stroke->setColor(Color(0xffff0000U));
    stroke->setWidth(2 * page->getHeight());
    stroke->addPoint(Point(0, page->getHeight() / 2));
    stroke->addPoint(Point(page->getWidth(), page->getHeight() / 2));
    edit([&](const DocumentWrite& write) { top->addElement(write, std::move(stroke)); });

    SidebarPreviewLayers rows(control.get(), false);
    SidebarPreviewLayerEntry entry(&rows, page, 2, "top", false);
    control->getScheduler()->addRepaintSidebar(&entry);
    ASSERT_TRUE(waitFor([&entry] {
        auto* surface = entry.getMiniature().surface.get();
        return surface && centreOf(surface) == 0xff0000U;
    }));

    edit([&] { drawn->setColor(Color(0xff00ff00U)); });
    layers()->deleteCurrentLayer();
    control->getScheduler()->addRepaintSidebar(&entry);
    runMainLoop(300);  // The picture must not change: give the job the time to run
    EXPECT_EQ(centreOf(entry.getMiniature().surface.get()), 0xff0000U);
}

/// Holds the document, so that a job which draws a page of it does not come to its end
class HeldDocument {
public:
    explicit HeldDocument(Document& doc):
            thread([this, &doc] {
                doc.lock();
                held.set_value();
                released = release.get_future().wait_for(std::chrono::seconds(5)) == std::future_status::ready;
                doc.unlock();
            }) {
        held.get_future().wait();
    }
    ~HeldDocument() { letGo(); }
    /// Returns false if whoever calls this has waited for the document
    bool letGo() {
        if (thread.joinable()) {
            release.set_value();
            thread.join();
        }
        return released;
    }

private:
    std::promise<void> held;
    std::promise<void> release;
    bool released = false;
    std::thread thread;
};

/// Scrolling drops cards whose pages are being drawn
TEST_F(SidebarPreviewTeardownGtkTest, anEntryGoesAwayWithoutWaitingForItsJobAndTheNextOneGetsThePicture) {
    const PoisonFreedMemory poison;
    SidebarPreviewPages sidebarPages(control.get());
    const PageRef page = control->getDocument()->getPage(0);
    auto* scheduler = control->getScheduler();
    const auto isTaken = [&](SidebarPreviewBaseEntry* entry) {
        return waitFor([&] { return !scheduler->existsSource(entry, JOB_TYPE_PREVIEW, JOB_PRIORITY_HIGH); });
    };
    runMainLoop();

    HeldDocument hold(*control->getDocument());
    auto entry = std::make_unique<ProbeEntry>(&sidebarPages, page);
    scheduler->addRepaintSidebar(entry.get());
    ASSERT_TRUE(isTaken(entry.get()));
    const auto picture = entry->getPicture();
    entry.reset();
    ASSERT_TRUE(hold.letGo()) << "the entry has waited for its job";
    EXPECT_TRUE(waitFor([&] { return picture->isUpToDate(picture->get()); }));

    ProbeEntry next(&sidebarPages, page);
    next.takePicture(picture);
    EXPECT_EQ(next.getMiniature().surface.get(), picture->get().surface.get());

    // The page changes while an older state of it is being drawn: that picture is an old one whenever it is finished
    HeldDocument again(*control->getDocument());
    scheduler->addRepaintSidebar(&next);
    ASSERT_TRUE(isTaken(&next));
    auto* before = picture->get().surface.get();
    picture->contentChanged();
    ASSERT_TRUE(again.letGo());
    EXPECT_TRUE(waitFor([&] { return picture->get().surface.get() != before; }));
    EXPECT_FALSE(picture->isUpToDate(picture->get()));
}

}  // namespace
