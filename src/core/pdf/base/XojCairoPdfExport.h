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

#include <cstddef>  // for size_t
#include <optional>  // for optional
#include <string>   // for string
#include <vector>   // for vector

#include <cairo.h>  // for CAIRO_VERSION, CAIRO_VERSION_ENCODE

#include "control/jobs/ExportParameters.h"  // for ExportBackgroundType, EXPORT...
#include "model/PageRef.h"               // for ConstPageRef
#include "util/ElementRange.h"           // for PageRangeVector
#include "view/DocumentView.h"           // for DocumentView

#include "PdfLinks.h"      // for ExportedPages, PdfLink
#include "XojPdfExport.h"  // for XojPdfExport
#include "filesystem.h"    // for path

class Document;
class ProgressListener;
class XojPage;

class XojCairoPdfExport: public XojPdfExport {
public:
    XojCairoPdfExport(const Document* doc, ProgressListener* progressListener);
    ~XojCairoPdfExport() override;

public:
    /**
     * Export without background
     */
    void setExportBackground(ExportBackgroundType exportBackground) override;

protected:
    bool writePdf(fs::path const& file, bool progressiveMode) override;
    bool writePdf(fs::path const& file, const PageRangeVector& range, bool progressiveMode) override;

private:
    /// Draws one PDF page of p: the given layers (hidden or not), or the visible ones. The caller holds the lock.
    void drawPdfPage(ConstPageRef p, const LayerRangeVector* layers, bool exportPdfBackground);

    /// Call collectExportedPages before: the outline leads to the pages of the export
    bool startPdf(const fs::path& file);
#if CAIRO_VERSION >= CAIRO_VERSION_ENCODE(1, 16, 0)
    /**
     * Populate the outline of the generated PDF using the outline of the
     * background PDF. Needs exportedPages.
     *
     * This requires features available only in cairo 1.16 or newer.
     */
    void populatePdfOutline();
#endif

protected:
    void configureCairoFontOptions();
    bool endPdf();
    size_t getPageCount() const;
    void exportPage(size_t page, bool exportPdfBackground = true);
    /**
     * Export as a PDF document where each additional layer creates a
     * new page */
    void exportPageLayers(size_t page);

    /// What is shown on each of the PDF pages which the progressive mode makes of one page
    std::vector<LayerRangeVector> progressiveSteps(const XojPage& page) const;
    /// The links of the elements in the given layers, or in the visible ones if there is no choice of layers. The
    /// caller holds the document lock.
    std::vector<xoj::pdf::PdfLink> linksOf(const XojPage& page, const LayerRangeVector* layers,
                                           const PageNumbers& pages) const;
    /// Tells the links which page of the PDF shows which page of the notebook. Returns the number of pages in the
    /// range.
    size_t collectExportedPages(const PageRangeVector& range, size_t pageCount, bool progressiveMode);

    /**
     * @brief Select layers to export by parsing str
     * @param rangeStr A string parsed to get a list of layers
     */
    void setLayerRange(const char* rangeStr) override;

protected:
    const Document* doc = nullptr;
    bool isCancelled() const override;
    std::string refusalToReplace(fs::path const& file) const override;
    void markWritten() override;
    ProgressListener* progressListener = nullptr;

    cairo_surface_t* surface = nullptr;
    cairo_t* cr = nullptr;

    ExportBackgroundType exportBackground = EXPORT_BACKGROUND_ALL;

    /// The pages of the PDF, if exportPage is to write the links
    std::optional<xoj::pdf::ExportedPages> exportedPages;

    std::unique_ptr<LayerRangeVector> layerRange;
    DocumentView documentView;
};
