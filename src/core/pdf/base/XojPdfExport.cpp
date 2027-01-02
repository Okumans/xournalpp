#include "XojPdfExport.h"

#include "control/exportformat/ReplacementFile.h"  // for ReplacementFile

XojPdfExport::XojPdfExport() = default;

XojPdfExport::~XojPdfExport() = default;

/**
 * Export without background
 */
void XojPdfExport::setExportBackground(ExportBackgroundType exportBackground) {
    // Does nothing in the base class
}

bool XojPdfExport::createPdf(fs::path const& file, bool progressiveMode) {
    return replacing(file, [&](fs::path const& at) { return writePdf(at, progressiveMode); });
}

bool XojPdfExport::createPdf(fs::path const& file, const PageRangeVector& range, bool progressiveMode) {
    return replacing(file, [&](fs::path const& at) { return writePdf(at, range, progressiveMode); });
}

bool XojPdfExport::replacing(fs::path const& target, const std::function<bool(fs::path const&)>& write) {
    if (isCancelled()) {
        lastError.clear();
        return false;
    }
    xoj::exporting::ReplacementFile file(target);
    if (!file.error().empty()) {
        lastError = isCancelled() ? std::string{} : file.error();
        return false;
    }
    if (!write(file.path())) {
        if (isCancelled()) {
            lastError.clear();
        }
        return false;
    }
    if (isCancelled()) {
        lastError.clear();
        return false;
    }
    lastError = refusalToReplace(target);
    if (!lastError.empty()) {
        return false;
    }
    lastError = file.commit();
    if (lastError.empty()) {
        markWritten();
        return true;
    }
    return false;
}
