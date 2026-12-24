/*
 * Xournal++
 *
 * A save, or an export to an XML format, writes what the document held when it was asked for: the canvas takes input
 * while the job waits and writes. The worker is held by a job ahead in the queue
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <string>

#include <gtest/gtest.h>
#include <gtk/gtk.h>
#include <zip.h>
#include <zlib.h>

#include "control/exportformat/ExportFormatRegistry.h"
#include "control/jobs/CustomExportJob.h"
#include "control/jobs/ExportParameters.h"
#include "control/jobs/SaveJob.h"
#include "control/xojfile/SaveHandler.h"
#include "undo/UndoRedoHandler.h"

#include "ToolFixture.h"

using namespace std::chrono_literals;

namespace {

/// A background job which stays in run() until released
struct HeldWorker {
    std::promise<void> reached;
    std::promise<void> release;
};

class HoldingJob final: public Job {
public:
    explicit HoldingJob(HeldWorker& state): state(state) {}
    JobType getType() override { return JOB_TYPE_AUTOSAVE; }

protected:
    ~HoldingJob() override = default;
    void run() override {
        state.reached.set_value();
        state.release.get_future().wait_for(10s);
    }

private:
    HeldWorker& state;
};

std::string gunzip(const fs::path& file) {
    std::string result;
    gzFile in = gzopen(file.string().c_str(), "rb");
    if (!in) {
        return result;
    }
    char buffer[4096];
    for (int n = gzread(in, buffer, sizeof(buffer)); n > 0; n = gzread(in, buffer, sizeof(buffer))) {
        result.append(buffer, static_cast<size_t>(n));
    }
    gzclose(in);
    return result;
}

/// The entries of a ZIP container in their order, with what they hold. Empty if the file is none
std::vector<std::pair<std::string, std::string>> zipEntries(const fs::path& file) {
    std::vector<std::pair<std::string, std::string>> entries;
    int error = 0;
    zip_t* zip = zip_open(file.string().c_str(), ZIP_RDONLY, &error);
    if (!zip) {
        return entries;
    }
    for (zip_int64_t i = 0; i < zip_get_num_entries(zip, 0); ++i) {
        zip_stat_t stat;
        zip_stat_index(zip, static_cast<zip_uint64_t>(i), 0, &stat);
        std::string content(stat.size, '\0');
        zip_file_t* f = zip_fopen_index(zip, static_cast<zip_uint64_t>(i), 0);
        zip_fread(f, content.data(), content.size());
        zip_fclose(f);
        entries.emplace_back(stat.name, std::move(content));
    }
    zip_close(zip);
    return entries;
}

class SaveOnUiThreadGtk: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
        dir = fs::path(g_get_tmp_dir()) / ("xoj-save-ui-" + std::to_string(getpid()));
        fs::create_directories(dir);
        control->getDocument()->setFilepath(dir / "doc.xopp");
        upper = addStroke(200);
        addStroke(400);
    }
    void TearDown() override {
        if (control) {
            tearDown();
            fs::remove_all(dir);
        }
    }

    void holdWorker() {
        auto* job = new HoldingJob(held);
        control->getScheduler()->addJob(job, JOB_PRIORITY_URGENT);
        job->unref();
        held.reached.get_future().wait();
    }

    /// Waits for every queued job, and for what they post
    void drainWorker() {
        HeldWorker last;
        last.release.set_value();
        auto* job = new HoldingJob(last);
        control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
        job->unref();
        last.reached.get_future().wait();
        // The job before it has ended, and posted what it had to
        pump();
    }

    void releaseWorker() {
        held.release.set_value();
        drainWorker();
    }

    void selectUpperStroke() {
        choose(TOOL_SELECT_RECT);
        view->onButtonPressEvent(pos(50, 150));
        view->onMotionNotifyEvent(pos(550, 250));
        view->onButtonReleaseEvent(pos(550, 250));
        pump();
        ASSERT_NE(xournal->getSelection(), nullptr);
    }

    static bool holdsRed(const std::string& xml) { return xml.find("#ff0000ff") != std::string::npos; }

    /// The XML of a saved .xopp, which may be a container
    static std::string xmlOf(const fs::path& file) {
        for (const auto& [name, content]: zipEntries(file)) {
            if (name == "content.xml") {
                return content;
            }
        }
        return gunzip(file);
    }

    fs::path dir;
    HeldWorker held;
    Stroke* upper = nullptr;
};

TEST_F(SaveOnUiThreadGtk, aSelectionTakenBeforeTheWriteIsInTheFile) {
    holdWorker();
    std::optional<bool> saved;
    control->save([&saved](bool ok) { saved = ok; });
    selectUpperStroke();
    releaseWorker();

    ASSERT_EQ(saved, std::optional<bool>(true));
    const std::string xml = xmlOf(dir / "doc.xopp");
    EXPECT_NE(xml.find("60 200 200 200"), std::string::npos) << xml;
    EXPECT_NE(xml.find("60 400 200 400"), std::string::npos) << xml;
}

TEST_F(SaveOnUiThreadGtk, aSaveWritesWhatTheDocumentHeldWhenItWasAskedFor) {
    holdWorker();
    std::optional<bool> saved;
    control->save([&saved](bool ok) { saved = ok; });
    // A selection is restyled without the document's lock: a worker reading it now would race with this
    selectUpperStroke();
    control->getUndoRedoHandler()->addUndoAction(xournal->getSelection()->setColor(Color(0xff0000U)));
    releaseWorker();

    ASSERT_EQ(saved, std::optional<bool>(true));
    EXPECT_FALSE(holdsRed(xmlOf(dir / "doc.xopp"))) << "the file was read from the document after the request";
    EXPECT_TRUE(control->getUndoRedoHandler()->isChanged()) << "the new colour is not in the file";
}

TEST_F(SaveOnUiThreadGtk, anExportWritesWhatTheDocumentHeldWhenItWasAskedFor) {
    holdWorker();
    auto parameters = std::make_unique<ExportParameters>();
    parameters->format = xoj::exporting::ExportFormatRegistry::builtin().find("xoj");
    ASSERT_NE(parameters->format, nullptr);
    auto* job = new CustomExportJob(control.get(), dir / "export.xoj", std::move(parameters));
    control->getScheduler()->addJob(job, JOB_PRIORITY_URGENT);
    job->unref();

    selectUpperStroke();
    control->getUndoRedoHandler()->addUndoAction(xournal->getSelection()->setColor(Color(0xff0000U)));
    releaseWorker();

    const std::string xml = gunzip(dir / "export.xoj");
    ASSERT_NE(xml.find("60 200 200 200"), std::string::npos) << xml;
    EXPECT_FALSE(holdsRed(xml)) << "the export read the document after the request";
}

/// The preview is rendered by the worker, after the contents were built: the file is what it was when the preview was
/// there first
class SavedPreview: public SaveOnUiThreadGtk {
protected:
    void expectSameFileAsWithThePreviewFirst() {
        const fs::path file = dir / "doc.xopp";
        const fs::path reference = dir / "reference" / "doc.xopp";
        fs::create_directories(reference.parent_path());
        Document* doc = control->getDocument();

        SaveJob::updatePreview(control.get());
        ASSERT_TRUE(doc->getPreview());
        SaveHandler handler;
        handler.prepareSave(doc, reference);
        handler.saveTo(reference);
        ASSERT_EQ(handler.getErrorMessage(), "");

        doc->lock();
        doc->setPreview(nullptr);
        doc->unlock();
        std::optional<bool> saved;
        control->save([&saved](bool ok) { saved = ok; });
        drainWorker();
        ASSERT_EQ(saved, std::optional<bool>(true));

        const auto expected = zipEntries(reference);
        const auto actual = zipEntries(file);
        ASSERT_EQ(actual.size(), expected.size());
        for (size_t i = 0; i < expected.size(); ++i) {
            EXPECT_EQ(actual[i].first, expected[i].first);
            EXPECT_TRUE(actual[i].second == expected[i].second) << expected[i].first;
        }
        if (expected.empty()) {
            EXPECT_EQ(gunzip(file), gunzip(reference));
        }
    }
};

TEST_F(SavedPreview, inAContainerWithItsPdf) {
    expectSameFileAsWithThePreviewFirst();
    bool hasPreview = false;
    for (const auto& [name, content]: zipEntries(dir / "doc.xopp")) {
        hasPreview = hasPreview || (name.find("preview") != std::string::npos ||
                                    name.find("thumbnail") != std::string::npos);
    }
    EXPECT_TRUE(hasPreview);
}

TEST_F(SavedPreview, inPlainXml) {
    page->setBackgroundType(PageType(PageTypeFormat::Lined));
    expectSameFileAsWithThePreviewFirst();
    EXPECT_TRUE(zipEntries(dir / "doc.xopp").empty());
    EXPECT_NE(gunzip(dir / "doc.xopp").find("<preview>"), std::string::npos);
}

}  // namespace
