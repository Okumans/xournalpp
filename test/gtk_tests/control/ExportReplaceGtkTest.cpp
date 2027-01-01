/*
 * Xournal++
 *
 * Every export format replaces its files only once they are written completely
 *
 * @license GNU GPLv2 or later
 */

#ifndef _WIN32

#include <csignal>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>
#include <string>

#include <gtest/gtest.h>
#include <gtk/gtk.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

#include "control/OutputSource.h"
#include "control/exportformat/ExportFormat.h"
#include "control/exportformat/ExportFormatRegistry.h"
#include "control/jobs/ExportParameters.h"
#include "control/jobs/ProgressListener.h"
#include "gui/dialog/FileChooserFiltersHelper.h"
#include "model/DocumentWrite.h"
#include "model/XojPage.h"

#include "ToolFixture.h"

namespace {

std::string content(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

std::set<std::string> filesIn(const fs::path& dir) {
    std::set<std::string> names;
    for (const auto& entry: fs::directory_iterator(dir)) {
        names.insert(entry.path().filename().string());
    }
    return names;
}

/// As a full disk does: no file may grow beyond a few bytes
class FullDisk {
public:
    FullDisk() {
        previousHandler = std::signal(SIGXFSZ, SIG_IGN);
        getrlimit(RLIMIT_FSIZE, &previous);
        rlimit small = previous;
        small.rlim_cur = 64;
        setrlimit(RLIMIT_FSIZE, &small);
    }
    ~FullDisk() {
        setrlimit(RLIMIT_FSIZE, &previous);
        std::signal(SIGXFSZ, previousHandler);
    }

private:
    rlimit previous{};
    void (*previousHandler)(int) = nullptr;
};

struct Export {
    std::shared_ptr<const xoj::exporting::ExportFormat> format;
    PdfExportBackend backend;
    std::string name;
};

class ExportReplace: public ::testing::Test, protected ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
        edit([&](const DocumentWrite& write) {
            control->getDocument()->addPage(write, std::make_shared<XojPage>(100.0, 100.0));
        });
        gchar* tmp = g_dir_make_tmp("xoj-export-XXXXXX", nullptr);
        ASSERT_NE(tmp, nullptr);
        dir = tmp;
        g_free(tmp);
    }
    void TearDown() override {
        if (control) {
            tearDown();
        }
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    static std::vector<Export> exports() {
        std::vector<Export> out;
        const xoj::exporting::ExportFormatRegistry registry;
        for (const auto& format: registry.getFormats()) {
            out.push_back({format, PdfExportBackend::DEFAULT, format->getId()});
            if (format->getCapabilities().pdfBackend) {
                out.push_back({format, PdfExportBackend::CAIRO, std::string(format->getId()) + " (cairo)"});
            }
        }
        return out;
    }

    static std::unique_ptr<ExportParameters> parameters(const Export& e) {
        return std::make_unique<ExportParameters>(ExportParameters{
                false, EXPORT_BACKGROUND_ALL, e.backend, {EXPORT_QUALITY_DPI, 20}, {{0, 1}}, e.format});
    }

    std::string run(const Export& e, const fs::path& target) {
        const auto params = parameters(e);
        const OutputSource source = control->handToOutput();
        DummyProgressListener progress;
        return e.format->run(control.get(), source, target, *params, progress);
    }

    std::vector<fs::path> outputs(const Export& e, const fs::path& target) {
        const auto params = parameters(e);
        return e.format->getOutputFiles(control->handToOutput(), target, *params);
    }

    static fs::path targetIn(const fs::path& folder, const Export& e) {
        return folder / (std::string("out.") + e.format->getFileType().extension);
    }

    /// An empty folder of its own for each format
    fs::path folderFor(const Export& e) {
        fs::path folder = dir / e.name;
        fs::create_directory(folder);
        return folder;
    }

    fs::path dir;
};

// R9-3, R9-7
TEST_F(ExportReplace, aFailedExportLeavesTheOldFilesAndNoOthers) {
    for (const Export& e: exports()) {
        SCOPED_TRACE(e.name);
        const fs::path folder = folderFor(e);
        const fs::path target = targetIn(folder, e);
        std::set<std::string> before;
        for (const fs::path& file: outputs(e, target)) {
            std::ofstream(file) << "the old export";
            before.insert(file.filename().string());
        }
        std::string error;
        {
            FullDisk full;
            error = run(e, target);
        }
        EXPECT_FALSE(error.empty()) << "reported as written";
        for (const fs::path& file: outputs(e, target)) {
            EXPECT_EQ(content(file).substr(0, 40), "the old export") << file;
        }
        EXPECT_EQ(filesIn(folder), before);
    }
}

TEST_F(ExportReplace, anExportReplacesWhatIsThereAndKeepsLinksAndPermissions) {
    const mode_t mask = ::umask(022);
    for (const Export& e: exports()) {
        SCOPED_TRACE(e.name);
        const fs::path folder = folderFor(e);
        const fs::path target = targetIn(folder, e);
        const auto files = outputs(e, target);

        // New files get the permissions any new file gets
        EXPECT_EQ(run(e, target), "");
        for (const fs::path& file: files) {
            EXPECT_EQ(fs::status(file).permissions() & fs::perms::all, static_cast<fs::perms>(0644)) << file;
        }

        // Through a link, to a file with permissions of its own
        std::set<std::string> expected;
        for (const fs::path& file: files) {
            fs::remove(file);
            const fs::path real = fs::path(file.string() + ".real");
            std::ofstream(real) << "the old export";
            fs::permissions(real, static_cast<fs::perms>(0640));
            fs::create_symlink(real.filename(), file);
            expected.insert({file.filename().string(), real.filename().string()});
        }
        EXPECT_EQ(run(e, target), "");
        auto found = filesIn(folder);
        // The background of a notebook is written next to it, under a name of its own
        std::erase_if(found, [&](const std::string& name) { return name.find(".bg.pdf") != std::string::npos; });
        for (const fs::path& file: files) {
            EXPECT_TRUE(fs::is_symlink(file)) << file;
            EXPECT_NE(content(file), "the old export") << file;
            EXPECT_EQ(fs::status(file).permissions() & fs::perms::all, static_cast<fs::perms>(0640)) << file;
        }
        EXPECT_EQ(found, expected);
    }
    ::umask(mask);
}

TEST_F(ExportReplace, aReadOnlyFileIsNotReplaced) {
    if (geteuid() == 0) {
        GTEST_SKIP() << "root writes read-only files";
    }
    for (const Export& e: exports()) {
        SCOPED_TRACE(e.name);
        const fs::path folder = folderFor(e);
        const fs::path target = targetIn(folder, e);
        std::set<std::string> before;
        for (const fs::path& file: outputs(e, target)) {
            std::ofstream(file) << "the old export";
            fs::permissions(file, static_cast<fs::perms>(0444));
            before.insert(file.filename().string());
        }
        EXPECT_NE(run(e, target), "");
        for (const fs::path& file: outputs(e, target)) {
            EXPECT_EQ(content(file), "the old export") << file;
        }
        EXPECT_EQ(filesIn(folder), before);
    }
}

}  // namespace

#endif
