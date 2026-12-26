#include "GuiLoadBenchmark.h"

#include <string>        // for string
#include <system_error>  // for error_code

#if defined(__unix__) || defined(__APPLE__)
#include <sys/resource.h>
#endif

#include "model/Document.h"  // for Document
#include "util/PathUtil.h"   // for hasPdfFileExt

namespace {

auto getPeakRssKiBForBenchmark() -> std::optional<long> {
#if defined(__unix__) || defined(__APPLE__)
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) != 0) {
        return std::nullopt;
    }
#if defined(__APPLE__)
    return usage.ru_maxrss / 1024;
#else
    return usage.ru_maxrss;
#endif
#else
    return std::nullopt;
#endif
}

}  // namespace

void GuiLoadBenchmark::documentIsReplaced(const Document& next) {
    if (this->guiLoadBenchmark) {
        // Opening a PDF, a picture or a template creates a new unsaved document, so its
        // document filepath intentionally differs from the source.
        if (next.getFilepath() == this->guiLoadBenchmark->filepath ||
            next.getMadeFrom() == this->guiLoadBenchmark->filepath ||
            Util::hasPdfFileExt(this->guiLoadBenchmark->filepath)) {
            this->guiLoadBenchmark->documentInstalled = true;
        } else {
            this->guiLoadBenchmark.reset();
        }
    }
}

void GuiLoadBenchmark::start(const fs::path& filepath) {
    if (const char* mode = g_getenv("XOPP_BENCHMARK_GUI_LOAD"); !filepath.empty() && mode != nullptr && *mode != '\0') {
        this->guiLoadBenchmark = Run{g_get_monotonic_time(), filepath, false, g_strcmp0(mode, "quit") == 0};
    } else {
        this->guiLoadBenchmark.reset();
    }
}

void GuiLoadBenchmark::reportFirstPageRendered() {
    if (!this->guiLoadBenchmark || !this->guiLoadBenchmark->documentInstalled) {
        return;
    }

    const double durationMs = static_cast<double>(g_get_monotonic_time() - this->guiLoadBenchmark->startedUs) / 1000.0;
    const bool quitAfterReport = this->guiLoadBenchmark->quitAfterReport;
    const auto peakRssKiB = getPeakRssKiBForBenchmark();
    std::error_code error;
    const auto fileBytes = fs::file_size(this->guiLoadBenchmark->filepath, error);

    this->doc->lock_shared();
    const auto pageCount = this->doc->getPageCount();
    this->doc->unlock_shared();

    const std::string peakRss = peakRssKiB ? std::to_string(*peakRssKiB) : "null";
    const std::string bytes = error ? "null" : std::to_string(fileBytes);
    g_message("XOPP_GUI_LOAD_RESULT {\"duration_ms\":%.3f,\"peak_rss_kib\":%s,\"file_bytes\":%s,"
              "\"page_count\":%" G_GSIZE_FORMAT "}",
              durationMs, peakRss.c_str(), bytes.c_str(), static_cast<gsize>(pageCount));
    this->guiLoadBenchmark.reset();

    if (quitAfterReport) {
        g_idle_add(
                +[](gpointer application) -> gboolean {
                    g_application_quit(G_APPLICATION(application));
                    return G_SOURCE_REMOVE;
                },
                this->gtkApp);
    }
}
