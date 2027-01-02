#include "XojCairoPdfExport.h"

#include <algorithm>  // for any_of, copy, min
#include <map>        // for map
#include <memory>     // for __shared_ptr_access
#include <mutex>      // for shared_lock
#include <shared_mutex>
#include <sstream>  // for ostringstream, operator<<
#include <stack>    // for stack
#include <utility>  // for pair, make_pair
#include <vector>   // for vector

#include <cairo-pdf.h>    // for cairo_pdf_surface_set_met...
#include <glib-object.h>  // for g_object_unref

#include "control/jobs/ProgressListener.h"  // for ProgressListener
#include "model/Document.h"                 // for Document
#include "model/Layer.h"                    // for Layer
#include "model/LinkDestination.h"          // for LinkDestination, XojLinkDest
#include "model/PageRef.h"                  // for PageRef
#include "model/PageType.h"                 // for PageType
#include "model/XojPage.h"                  // for XojPage
#include "pdf/base/XojPdfPage.h"            // for XojPdfPageSPtr, XojPdfPage
#include "util/Assert.h"                    // for xoj_assert
#include "util/PlaceholderString.h"         // for PlaceholderString
#include "util/StringUtils.h"               // for char_cast
#include "util/Util.h"                      // for npos
#include "util/i18n.h"                      // for _, FS, _F
#include "util/serdesstream.h"              // for serdes_stream

#include "config.h"      // for PROJECT_STRING
#include "filesystem.h"  // for path

XojCairoPdfExport::XojCairoPdfExport(const Document* doc, ProgressListener* progressListener):
        doc(doc), progressListener(progressListener) {}

XojCairoPdfExport::~XojCairoPdfExport() {
    if (this->surface != nullptr) {
        endPdf();
    }
}

/**
 * Export without background
 */
void XojCairoPdfExport::setExportBackground(ExportBackgroundType exportBackground) {
    this->exportBackground = exportBackground;
}

auto XojCairoPdfExport::startPdf(const fs::path& file) -> bool {
    this->surface = cairo_pdf_surface_create(char_cast(file.u8string().c_str()), 0, 0);
    this->cr = cairo_create(surface);

#if CAIRO_VERSION >= CAIRO_VERSION_ENCODE(1, 16, 0)
    std::shared_lock lock(*doc);
    cairo_pdf_surface_set_metadata(surface, CAIRO_PDF_METADATA_TITLE,
                                   char_cast(doc->getFilepath().filename().u8string().c_str()));
    cairo_pdf_surface_set_metadata(surface, CAIRO_PDF_METADATA_CREATOR, PROJECT_STRING);
    this->populatePdfOutline();
#endif
    configureCairoFontOptions();

    return cairo_surface_status(this->surface) == CAIRO_STATUS_SUCCESS;
}

void XojCairoPdfExport::configureCairoFontOptions() {
    // Turn on font hint metrics, for consistency with text display in the app
    cairo_font_options_t* fontOptions = cairo_font_options_create();
    cairo_font_options_set_hint_metrics(fontOptions, CAIRO_HINT_METRICS_ON);
    cairo_set_font_options(cr, fontOptions);
    cairo_font_options_destroy(fontOptions);
}

#if CAIRO_VERSION >= CAIRO_VERSION_ENCODE(1, 16, 0)
void XojCairoPdfExport::populatePdfOutline() {
    const auto& toc = doc->getContents();
    if (toc.empty()) {
        return;
    }

    // The same outline as that of QPdfExport: a bookmark of a page which is not exported goes, its children take its
    // place. A heading without a target stays one.
    auto addEntries = [&](auto& self, const std::vector<TocEntry>& entries, int parentId) -> void {
        for (const auto& entry: entries) {
            const auto& dest = entry.dest;
            auto link = serdes_stream<std::ostringstream>();
            if (const auto uri = dest.getURI()) {
                link << xoj::pdf::uriAttribute(xoj::pdf::toUri(*uri));
            } else if (dest.getPdfPage() != npos) {
                const auto number = exportedPages->numberOfPdfPage(dest.getPdfPage());
                if (!number) {
                    self(self, entry.children, parentId);
                    continue;
                }
                link << "page=" << *number + 1;
                if (dest.shouldChangeLeft() && dest.shouldChangeTop()) {
                    link << " pos=[" << dest.getLeft() << " " << dest.getTop() << "]";
                }
            }
            const auto outlineFlags = dest.getExpand() ? CAIRO_PDF_OUTLINE_FLAG_OPEN : 0;
            const int id =
                    cairo_pdf_surface_add_outline(this->surface, parentId, entry.title.c_str(), link.str().c_str(),
                                                  static_cast<cairo_pdf_outline_flags_t>(outlineFlags));
            self(self, entry.children, id);
        }
    };

    addEntries(addEntries, toc, CAIRO_PDF_OUTLINE_ROOT);
}
#endif

bool XojCairoPdfExport::endPdf() {
    cairo_surface_finish(this->surface);
    bool success = cairo_surface_status(this->surface) == CAIRO_STATUS_SUCCESS;
    if (!success) {
        this->lastError = _("Error while finalizing the PDF Cairo surface");
        this->lastError += "\nCairo error: ";
        this->lastError += cairo_status_to_string(cairo_surface_status(this->surface));
    }
    cairo_destroy(this->cr);
    this->cr = nullptr;
    cairo_surface_destroy(this->surface);
    this->surface = nullptr;
    return success;
}

// The canvas takes input while a document is exported: every read of the document below holds its (not recursive) lock,
// one page at a time, so that the pen waits for at most one page.

auto XojCairoPdfExport::getPageCount() const -> size_t {
    std::shared_lock lock(*doc);
    return doc->getPageCount();
}

void XojCairoPdfExport::exportPage(size_t page, bool exportPdfBackground) {
    std::shared_lock lock(*doc);
    ConstPageRef p = doc->getPage(page);
    if (!p) {
        g_warning("XojCairoPdfExport::exportPage(): missing page %zu", page);
        return;
    }
    drawPdfPage(p, layerRange.get(), exportPdfBackground);
}

void XojCairoPdfExport::drawPdfPage(ConstPageRef p, const LayerRangeVector* layers, bool exportPdfBackground) {
    cairo_pdf_surface_set_size(this->surface, p->getWidth(), p->getHeight());

    cairo_save(this->cr);

    // For a better pdf quality, we use a dedicated pdf rendering
    if (exportPdfBackground && p->getBackgroundType().isPdfPage() && p->isLayerVisible(0) &&
        exportBackground != EXPORT_BACKGROUND_NONE) {
        auto pgNo = p->getPdfPageNr();
        XojPdfPageSPtr popplerPage = doc->getPdfPage(pgNo);
        if (popplerPage) {
            popplerPage->renderForPrinting(cr);
        } else {
            g_warning("XojCairoPdfExport::exportPage(): missing PDF page %zu", pgNo);
        }
    }

    xoj::view::BackgroundFlags flags = xoj::view::BACKGROUND_WITHOUT_PDF;
    flags.showImage = exportBackground == EXPORT_BACKGROUND_NONE ? xoj::view::HIDE_IMAGE_BACKGROUND :
                                                                   xoj::view::SHOW_IMAGE_BACKGROUND;
    flags.showRuling = exportBackground <= EXPORT_BACKGROUND_UNRULED ? xoj::view::HIDE_RULING_BACKGROUND :
                                                                       xoj::view::SHOW_RULING_BACKGROUND;

    if (layers) {
        this->documentView.drawLayersOfPage(*layers, p, this->cr, true /* dont render eraseable */, flags);
    } else {
        this->documentView.drawPage(p, this->cr, true /* dont render eraseable */, flags);
    }

    if (exportedPages) {
        xoj::pdf::writeLinks(this->cr, linksOf(*p, layers, *exportedPages));
    }

    // next page
    cairo_show_page(this->cr);
    cairo_restore(this->cr);
}

auto XojCairoPdfExport::linksOf(const XojPage& page, const LayerRangeVector* range, const PageNumbers& pages) const
        -> std::vector<xoj::pdf::PdfLink> {
    const size_t pdfPageNr = page.getPdfPageNr();
    const XojPdfPageSPtr background = pdfPageNr == npos ? nullptr : doc->getPdfPage(pdfPageNr);
    if (!range) {
        return xoj::pdf::collectLinks(xoj::pdf::visibleLayersOf(page), pages, background.get());
    }
    const auto all = page.getLayersView();
    std::vector<const Layer*> layers;
    for (size_t i = 0; i < all.size(); i++) {
        if (std::any_of(range->begin(), range->end(), [i](const auto& e) { return e.first <= i && i <= e.last; })) {
            layers.push_back(all[i]);
        }
    }
    return xoj::pdf::collectLinks(layers, pages, background.get());
}

// export layers one by one to produce as many PDF pages as there are layers.
void XojCairoPdfExport::exportPageLayers(size_t page) {
    std::shared_lock lock(*doc);
    ConstPageRef p = doc->getPage(page);
    if (!p) {
        g_warning("XojCairoPdfExport::exportPageLayers(): missing page %zu", page);
        return;
    }

    for (const auto& layers: progressiveSteps(*p)) {
        drawPdfPage(p, &layers, true);
    }
}

// The first PDF page shows the first layer, the last one all of them, hidden layers included. A layer range given by
// the user restricts which layers these are.
auto XojCairoPdfExport::progressiveSteps(const XojPage& page) const -> std::vector<LayerRangeVector> {
    std::vector<LayerRangeVector> steps;
    LayerRangeVector shown;
    for (size_t top = 0; top < page.getLayerCount(); ++top) {
        const bool chosen = !layerRange || std::any_of(layerRange->begin(), layerRange->end(), [top](const auto& e) {
            return e.first <= top && top <= e.last;
        });
        if (chosen) {
            shown.emplace_back(top, top);
            steps.push_back(shown);
        }
    }
    // A page none of whose layers is chosen is still exported, with its background
    if (steps.empty() && layerRange) {
        steps.emplace_back();
    }
    return steps;
}

auto XojCairoPdfExport::collectExportedPages(const PageRangeVector& range, size_t pageCount, bool progressiveMode)
        -> size_t {
    std::shared_lock lock(*doc);
    size_t count = 0;
    exportedPages.emplace();
    for (const auto& e: range) {
        xoj_assert(e.last >= e.first);  // Ok, when the PageRangeVector was the result of parsing
        for (size_t i = e.first; i <= std::min(e.last, pageCount - 1); i++) {
            if (const ConstPageRef page = doc->getPage(i)) {
                exportedPages->add(*page, progressiveMode ? progressiveSteps(*page).size() : 1);
            }
            count++;
        }
    }
    return count;
}

auto XojCairoPdfExport::writePdf(fs::path const& file, const PageRangeVector& range, bool progressiveMode) -> bool {
    const size_t pageCount = getPageCount();
    if (range.empty() || pageCount == 0) {
        this->lastError = _("No pages to export!");
        return false;
    }

    const size_t count = collectExportedPages(range, pageCount, progressiveMode);

    if (!startPdf(file)) {
        this->lastError = _("Failed to initialize PDF Cairo surface");
        this->lastError += "\nCairo error: ";
        this->lastError += cairo_status_to_string(cairo_surface_status(this->surface));
        return false;
    }

    if (this->progressListener) {
        this->progressListener->setMaximumState(count);
    }

    size_t c = 0;
    for (const auto& e: range) {
        if (e.first >= pageCount) {
            continue;
        }
        auto max = std::min(e.last, pageCount - 1);  // Should be e.last for parsed PageRangeVector
        for (size_t i = e.first; i <= max && !isCancelled(); i++) {
            if (progressiveMode) {
                exportPageLayers(i);
            } else {
                exportPage(i);
            }

            if (this->progressListener) {
                ++c;
                this->progressListener->setCurrentState(c, FS(_F("page {1} of {2}") % c % count));
            }
        }
    }

    return endPdf();
}

auto XojCairoPdfExport::writePdf(fs::path const& file, bool progressiveMode) -> bool {
    if (getPageCount() < 1) {
        lastError = _("No pages to export!");
        return false;
    }

    const size_t count = getPageCount();
    collectExportedPages({{0, count - 1}}, count, progressiveMode);

    if (!startPdf(file)) {
        this->lastError = _("Failed to initialize PDF Cairo surface");
        this->lastError += "\nCairo error: ";
        this->lastError += cairo_status_to_string(cairo_surface_status(this->surface));
        return false;
    }

    if (this->progressListener) {
        this->progressListener->setMaximumState(count);
    }

    for (size_t i = 0; i < count && !isCancelled(); i++) {
        if (progressiveMode) {
            exportPageLayers(i);
        } else {
            exportPage(i);
        }

        if (this->progressListener) {
            this->progressListener->setCurrentState(i + 1, FS(_F("page {1} of {2}") % (i + 1) % count));
        }
    }

    return endPdf();
}

auto XojCairoPdfExport::isCancelled() const -> bool {
    return this->progressListener && this->progressListener->isCancelled();
}

auto XojCairoPdfExport::refusalToReplace(fs::path const& file) const -> std::string {
    return this->progressListener ? this->progressListener->refusalToReplace(file) : std::string();
}

void XojCairoPdfExport::markWritten() {
    if (this->progressListener) {
        this->progressListener->markWritten();
    }
}

void XojCairoPdfExport::setLayerRange(const char* rangeStr) {
    if (rangeStr) {
        // Use no upper bound for layer indices, as the maximal value can vary between pages
        layerRange =
                std::make_unique<LayerRangeVector>(ElementRange::parse(rangeStr, std::numeric_limits<size_t>::max()));
    }
}
