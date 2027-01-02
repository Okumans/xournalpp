/*
 * Xournal++
 *
 * PDF Document Export Abstraction Interface
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <string>

#include "control/jobs/ExportParameters.h"
#include "util/ElementRange.h"

#include "filesystem.h"

class XojPdfExport {
public:
    XojPdfExport();
    virtual ~XojPdfExport();

public:
    /// Writes the PDF next to `file`, and replaces it once that is complete. See xoj::exporting::ReplacementFile
    bool createPdf(fs::path const& file, bool progressiveMode);
    bool createPdf(fs::path const& file, const PageRangeVector& range, bool progressiveMode);
    std::string getLastError() const { return lastError; }

    /**
     * Export without background
     */
    virtual void setExportBackground(ExportBackgroundType exportBackground);

    /**
     * @brief Select layers to export by parsing str
     * @param rangeStr A string parsed to get a list of layers
     */
    virtual void setLayerRange(const char* rangeStr) = 0;

protected:
    /// Whether the export is to stop: writePdf() returns early then, and the target stays as it is
    virtual bool isCancelled() const { return false; }
    /// See ProgressListener
    virtual std::string refusalToReplace(fs::path const&) const { return {}; }
    /// Called once the target file has been replaced
    virtual void markWritten() {}
    /// Writes the whole PDF into `file`. Sets lastError and returns false if it could not.
    virtual bool writePdf(fs::path const& file, bool progressiveMode) = 0;
    virtual bool writePdf(fs::path const& file, const PageRangeVector& range, bool progressiveMode) = 0;

    std::string lastError;

private:
    bool replacing(fs::path const& target, const std::function<bool(fs::path const&)>& write);
};
