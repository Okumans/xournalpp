/*
 * Xournal++
 *
 * A PDF and its pages are copied, compared and let go of during a render; poppler releases them after it
 *
 * @license GNU GPLv2 or later
 */

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include <cairo-pdf.h>
#include <glib-object.h>
#include <gtest/gtest.h>

#include "control/XournalMain.h"
#include "pdf/base/XojPdfDocument.h"
#include "pdf/base/XojPdfPage.h"
#include "pdf/popplerapi/PopplerRelease.h"
#include "util/LeavableThread.h"
#include "util/raii/CairoWrappers.h"

#include "DeathTestLocale.h"
#include "PdfLibraryHold.h"

namespace {
XojPdfDocument somePdf() {
    auto data = std::make_unique<std::string>();
    {
        const xoj::util::CairoSurfaceSPtr surface(cairo_pdf_surface_create_for_stream(
                                                          [](void* out, const unsigned char* bytes, unsigned int n) {
                                                              static_cast<std::string*>(out)->append(
                                                                      reinterpret_cast<const char*>(bytes), n);
                                                              return CAIRO_STATUS_SUCCESS;
                                                          },
                                                          data.get(), 100, 100),
                                                  xoj::util::adopt);
        const xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
        cairo_paint(cr.get());
        cairo_surface_finish(surface.get());
    }
    XojPdfDocument doc;
    EXPECT_TRUE(doc.load(std::move(data), "", nullptr));
    return doc;
}

TEST(PopplerRelease, nobodyWaitsForARender) {
    XojPdfDocument doc = somePdf();
    XojPdfPageSPtr page = doc.getPage(0);
    xoj::test::PdfLibraryHold library(doc.getPage(0));

    XojPdfDocument copy(doc);
    EXPECT_TRUE(copy == doc);
    XojPdfDocument assigned;
    assigned = copy;
    EXPECT_TRUE(assigned.isLoaded());
    EXPECT_EQ(assigned.getPageCount(), 1U);
    copy.reset();
    EXPECT_FALSE(copy == doc);
    assigned = XojPdfDocument();
    page.reset();
    doc.reset();
    EXPECT_TRUE(library.isHeld());

    library.release();
    xoj::popplerapi::finishReleases();
}

/// The finalizers run in the last of these
TEST(PopplerRelease, theLastReleaseHasTheMutexAndIsInAnotherThread) {
    struct Seen {
        std::shared_ptr<std::mutex> mutex = std::make_shared<std::mutex>();
        std::atomic<bool> released{false};
        std::thread::id thread;
        bool wasLocked = false;
    } seen;
    auto* object = static_cast<GObject*>(g_object_new(G_TYPE_OBJECT, nullptr));
    g_object_weak_ref(
            object,
            +[](gpointer data, GObject*) {
                auto* s = static_cast<Seen*>(data);
                s->thread = std::this_thread::get_id();
                s->wasLocked = !std::async(std::launch::async, [s] {
                                    return std::unique_lock(*s->mutex, std::try_to_lock).owns_lock();
                                }).get();
                s->released = true;
            },
            &seen);
    auto first = xoj::popplerapi::adoptObject(object, seen.mutex);
    auto second = first;
    first.reset();
    {
        const std::lock_guard render(*seen.mutex);
        second.reset();
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        EXPECT_FALSE(seen.released);
    }
    xoj::popplerapi::finishReleases();
    EXPECT_TRUE(seen.released);
    EXPECT_TRUE(seen.wasLocked);
    EXPECT_NE(seen.thread, std::this_thread::get_id());
}

/// Its first release comes when the program is about to end
TEST(PopplerRelease, aThreadWhichWasLeftMayLetGoOfAPdfUntilTheEndOfTheProgram) {
    testing::GTEST_FLAG(death_test_style) = "threadsafe";
    const xoj::test::DeathTestLocale locale;
    EXPECT_EXIT(
            {
                xoj::util::LeavableThread thread;
                std::promise<void> outside;
                thread.start([&outside](xoj::util::LeavableThread::Owner& owner) {
                    (void)owner.workWithout([&outside] {
                        outside.set_value();
                        std::this_thread::sleep_for(std::chrono::milliseconds(100));
                        const auto mutex = std::make_shared<std::mutex>();
                        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
                        while (std::chrono::steady_clock::now() < end) {
                            xoj::popplerapi::releaseLater([] {}, mutex);
                        }
                    });
                });
                outside.get_future().wait();
                thread.leave();
                XournalMain::waitForThreads();
                std::exit(0);
            },
            testing::ExitedWithCode(0), "");
}
}  // namespace
