/*
 * Xournal++
 *
 * State which a background job uses while the UI thread changes or waits for it: the job is held at a known point
 *
 * @license GNU GPLv2 or later
 */

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <future>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <thread>

#include <cairo-pdf.h>
#include <gtest/gtest.h>

#include "control/PdfCache.h"
#include "control/exportformat/PngExportFormat.h"
#include "control/jobs/ImageExport.h"
#include "control/jobs/Job.h"
#include "control/jobs/ProgressListener.h"
#include "control/jobs/XournalScheduler.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/DocumentListener.h"
#include "model/XojPage.h"
#include "pdf/base/XojPdfDocument.h"
#include "util/raii/CairoWrappers.h"

#include "filesystem.h"

using namespace std::chrono_literals;

namespace {

/// Where the other thread stops until the test lets it go on
struct Gate {
    std::promise<void> reached;
    std::promise<void> release;
    std::shared_future<void> released = release.get_future().share();

    void stop() {
        reached.set_value();
        released.wait_for(10s);
    }
};

/// A PDF document whose getPage() waits at the gate, and which tells whether it was destroyed meanwhile
struct HeldPdfState {
    XojPdfDocument real;
    Gate gate;
    std::atomic<const void*> inGetPage{nullptr};
    std::atomic<bool> destroyedInUse{false};
    std::atomic<bool> hold{false};
};

class HeldPdfDocument final: public XojPdfDocumentInterface {
public:
    explicit HeldPdfDocument(std::shared_ptr<HeldPdfState> state): state(std::move(state)) {}
    ~HeldPdfDocument() override {
        if (state->inGetPage == this) {
            state->destroyedInUse = true;
        }
    }

    std::unique_ptr<XojPdfDocumentInterface> clone() const override { return std::make_unique<HeldPdfDocument>(state); }
    void assign(XojPdfDocumentInterface* doc) override { state = static_cast<HeldPdfDocument*>(doc)->state; }
    bool equals(XojPdfDocumentInterface* doc) const override { return this == doc; }
    bool save(fs::path const&, GError**) const override { return false; }
    bool load(fs::path const&, std::string, GError**) override { return false; }
    bool load(std::unique_ptr<std::string>, std::string, GError**) override { return false; }
    bool load(std::shared_ptr<const std::string>, std::string, GError**) override { return false; }
    bool isLoaded() const override { return true; }
    void reset() override {}
    XojPdfPageSPtr getPage(size_t page) const override {
        const auto held = state;  // this may be gone after the gate
        if (held->hold.exchange(false)) {
            held->inGetPage = this;
            held->gate.stop();
            held->inGetPage = nullptr;
        }
        return held->real.getPage(page);
    }
    size_t getPageCount() const override { return 1; }
    XojPdfBookmarkIterator* getContentsIter() const override { return nullptr; }

private:
    std::shared_ptr<HeldPdfState> state;
};

void writePdf(const fs::path& file) {
    xoj::util::CairoSurfaceSPtr surface(cairo_pdf_surface_create(file.string().c_str(), 200, 200), xoj::util::adopt);
    xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
    cairo_show_page(cr.get());
}

TEST(SharedStateRace, thePdfOfARunningRenderStaysAndItsPageIsNotKeptForTheNextPdf) {
    const fs::path file = fs::temp_directory_path() / "xopp-held-pdf.pdf";
    writePdf(file);
    auto state = std::make_shared<HeldPdfState>();
    GError* error = nullptr;
    ASSERT_TRUE(state->real.load(file, "", &error));

    XojPdfDocument document(std::make_unique<HeldPdfDocument>(state));
    PdfCache cache(document, nullptr);
    cache.setMaxSize(4);
    state->hold = true;

    std::thread render([&] {
        xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 200, 200),
                                            xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
        cache.render(cr.get(), 0, 1.0, 200, 200);
    });
    state->gate.reached.get_future().wait();

    // As the document changes while a page is rendered
    cache.setDocument(XojPdfDocument(std::make_unique<HeldPdfDocument>(std::make_shared<HeldPdfState>())));
    EXPECT_FALSE(state->destroyedInUse);

    state->gate.release.set_value();
    render.join();
    EXPECT_FALSE(cache.getCachedZoom(0).has_value()) << "a page of the old PDF is shown for the new one";
    fs::remove(file);
}

/// A background job which stays in run() until released
class HeldJob final: public Job {
public:
    HeldJob(Gate& gate, JobType type, void* source): gate(gate), type(type), source(source) {}
    JobType getType() override { return type; }
    void* getSource() override { return source; }

protected:
    ~HeldJob() override = default;
    void run() override { gate.stop(); }

private:
    Gate& gate;
    JobType type;
    void* source;
};

class SchedulerWaitTest: public ::testing::Test {
protected:
    void hold(JobType type, void* source) {
        scheduler.start();
        auto* job = new HeldJob(gate, type, source);
        scheduler.addJob(job, JOB_PRIORITY_NONE);
        job->unref();
        gate.reached.get_future().wait();
    }

    /// removeSidebar(preview) on another thread
    std::future<void> remove(void* preview) {
        return std::async(std::launch::async,
                          [this, preview] { scheduler.removeSidebar(static_cast<SidebarPreviewBaseEntry*>(preview)); });
    }

    Gate gate;
    XournalScheduler scheduler;
    int entry = 0;
    int other = 0;
};

TEST_F(SchedulerWaitTest, removingASourceDoesNotWaitForAnUnrelatedJob) {
    hold(JOB_TYPE_AUTOSAVE, nullptr);
    auto removed = remove(&entry);
    EXPECT_EQ(removed.wait_for(2s), std::future_status::ready);
    gate.release.set_value();
    removed.wait();
    scheduler.stop();
}

TEST_F(SchedulerWaitTest, removingASourceWaitsForItsRunningJob) {
    hold(JOB_TYPE_PREVIEW, &entry);
    auto removed = remove(&entry);
    EXPECT_EQ(removed.wait_for(200ms), std::future_status::timeout);
    gate.release.set_value();
    removed.wait();
    scheduler.stop();
}

class NoProgress: public ProgressListener {
public:
    void setMaximumState(size_t) override {}
    void setCurrentState(size_t) override {}
};

TEST(SharedStateRace, anImageExportKeepsItsOwnPageRange) {
    const fs::path dir = fs::temp_directory_path() / "xopp-image-export-range";
    fs::remove_all(dir);
    fs::create_directories(dir);
    DocumentHandler handler;
    Document doc(&handler);
    doc.lock();
    doc.addPage(std::make_shared<XojPage>(100, 100));
    doc.addPage(std::make_shared<XojPage>(100, 100));
    doc.unlock();

    const xoj::exporting::PngExportFormat png;
    PageRangeVector range = {{0, 1}};
    ImageExport exporter(&doc, dir / "out.png", png, EXPORT_BACKGROUND_ALL, range);
    range.assign({{0, 0}});  // the caller's is gone or changed by the time the job runs

    NoProgress progress;
    exporter.exportGraphics(&progress);
    EXPECT_TRUE(fs::exists(dir / "out-2.png"));
    fs::remove_all(dir);
}

TEST(SharedStateRaceDeathTest, aListenerWhichOutlivesItsHandlerForgetsIt) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_EXIT(
            {
                DocumentListener listener;
                alignas(DocumentHandler) unsigned char memory[sizeof(DocumentHandler)];
                auto* handler = new (memory) DocumentHandler();
                listener.registerListener(handler);
                handler->~DocumentHandler();
                std::memset(memory, 0x5a, sizeof(memory));  // gone for good
                listener.unregisterListener();
                std::exit(0);
            },
            ::testing::ExitedWithCode(0), "");
}

}  // namespace
