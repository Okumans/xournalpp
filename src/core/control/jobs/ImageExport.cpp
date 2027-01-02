#include "ImageExport.h"

#include <cstddef>  // for size_t
#include <memory>   // for __shared_ptr_access, allocat...
#include <utility>  // for move
#include <vector>   // for vector

#include "control/OutputSource.h"                        // for OutputSource
#include "control/exportformat/BackgroundPdf.h"          // for refusalToExport
#include "control/exportformat/PageImageExportFormat.h"  // for PageImageExportFormat
#include "control/jobs/ExportParameters.h"               // for EXPORT_BACKGROUND_NONE, EXPO...
#include "model/Document.h"                              // for Document
#include "model/PageRef.h"                               // for PageRef
#include "model/PageType.h"                              // for PageType
#include "model/XojPage.h"                               // for XojPage
#include "pdf/base/XojPdfPage.h"                         // for XojPdfPageSPtr, XojPdfPage
#include "util/PlaceholderString.h"                      // for PlaceholderString
#include "util/ReplacementSet.h"                         // for ReplacementSet
#include "util/i18n.h"                                   // for _, FS, _F
#include "view/DocumentView.h"                           // for DocumentView
#include "view/LayerView.h"
#include "view/View.h"
#include "view/background/BackgroundView.h"
#include "view/background/PlainBackgroundView.h"

#include "ProgressListener.h"  // for ProgressListener

using std::string;


ImageExport::ImageExport(const OutputSource& source, fs::path file, const xoj::exporting::PageImageExportFormat& format,
                         ExportBackgroundType exportBackground, const PageRangeVector& exportRange):
        doc(source.document()),
        file(std::move(file)),
        imageFormat(format),
        exportBackground(exportBackground),
        exportRange(exportRange) {}

ImageExport::~ImageExport() = default;

/**
 * @brief Set a quality level for PNG exports
 * @param qParam A quality parameter for the export
 */
void ImageExport::setQualityParameter(RasterImageQualityParameter qParam) { this->qualityParameter = qParam; }

/**
 * @brief Set a quality level for PNG exports
 * @param criterion A quality criterion for the export
 * @param value The target value of this criterion
 */
void ImageExport::setQualityParameter(ExportQualityCriterion criterion, int value) {
    this->qualityParameter = RasterImageQualityParameter(criterion, value);
}

/**
 * @brief Select layers to export by parsing str
 * @param rangeStr A string parsed to get a list of layers
 */
void ImageExport::setLayerRange(const char* rangeStr) {
    if (rangeStr) {
        // Use no upper bound for layer indices, as the maximal value can vary between pages
        layerRange =
                std::make_unique<LayerRangeVector>(ElementRange::parse(rangeStr, std::numeric_limits<size_t>::max()));
    }
}

/**
 * @brief Get the last error message
 * @return The last error message to show to the user
 */
auto ImageExport::getLastErrorMsg() const -> string { return lastError; }

/**
 * @brief Create Cairo surface for a given page
 * @param width the width of the page being exported
 * @param height the height of the page being exported
 * @param id the id of the page being exported
 */
void ImageExport::createSurface(double width, double height, const fs::path& output) {
    const auto page = imageFormat.createSurface(width, height, output, qualityParameter);
    this->surface = page.surface;
    this->cr = cairo_create(this->surface);
    cairo_scale(this->cr, page.scale, page.scale);
}

/**
 * Free / store the surface
 */
auto ImageExport::freeSurface(const fs::path& output) -> bool {
    cairo_destroy(this->cr);

    cairo_status_t status = imageFormat.writeSurface(surface, output);
    // An SVG is only written when its surface is finished: ask then
    cairo_surface_finish(surface);
    if (status == CAIRO_STATUS_SUCCESS) {
        status = cairo_surface_status(surface);
    }
    cairo_surface_destroy(surface);

    return status == CAIRO_STATUS_SUCCESS;
}

/**
 * @brief Get a filename with a (page) number appended
 * @param no The appended number. If no==-1, does not append anything.
 * e.g. .../export-2.png, if the no is -1, return .../export.png
 *
 * @return The filename
 */
auto ImageExport::getFilenameWithNumber(size_t no) const -> fs::path {
    if (no == SINGLE_PAGE) {
        // No number to add
        return file;
    }

    auto ext = file.extension();
    auto path(file);
    path.replace_extension();
    (path += (std::string("-") + std::to_string(no))) += ext;
    return path;
}

/**
 * @brief Export a single PNG/SVG page
 * @param pageId The index of the page being exported
 * @param id The number of the page being exported
 * @param view A DocumentView for drawing the page
 */
auto ImageExport::exportImagePage(size_t pageId, const fs::path& output, DocumentView& view) -> PageResult {
    std::shared_lock<Document> lock(*doc);
    ConstPageRef page = doc->getPage(pageId);
    if (!page) {
        g_warning("ImageExport::exportImagePage(): missing page %zu", pageId);
        this->lastError = _("Error save image #1");
        return PageResult::MISSING;
    }

    createSurface(page->getWidth(), page->getHeight(), output);

    cairo_status_t state = cairo_surface_status(this->surface);
    if (state != CAIRO_STATUS_SUCCESS) {
        cairo_destroy(this->cr);
        cairo_surface_destroy(this->surface);
        this->lastError = _("Error save image #1");
        return PageResult::NOT_WRITTEN;
    }

    // A hidden background is nothing: transparent if the export has no background, else white
    if (!page->isLayerVisible(0)) {
        if (exportBackground != EXPORT_BACKGROUND_NONE) {
            xoj::view::PlainBackgroundView(page->getWidth(), page->getHeight(), Colors::white).draw(cr);
        }
    } else if (page->getBackgroundType().isPdfPage() && exportBackground != EXPORT_BACKGROUND_NONE) {
        // Handle the pdf page separately, to call renderForPrinting for better quality.
        auto pgNo = page->getPdfPageNr();
        XojPdfPageSPtr popplerPage = doc->getPdfPage(pgNo);
        if (!popplerPage) {
            this->lastError = _("Error while exporting the pdf background: I cannot find the pdf page number ");
            this->lastError += std::to_string(pgNo);
        } else {
            imageFormat.renderPdfPage(*popplerPage, cr);
        }
    }

    xoj::view::BackgroundFlags flags = xoj::view::BACKGROUND_WITHOUT_PDF;
    flags.showImage = exportBackground == EXPORT_BACKGROUND_NONE ? xoj::view::HIDE_IMAGE_BACKGROUND :
                                                                   xoj::view::SHOW_IMAGE_BACKGROUND;
    flags.showRuling = exportBackground <= EXPORT_BACKGROUND_UNRULED ? xoj::view::HIDE_RULING_BACKGROUND :
                                                                       xoj::view::SHOW_RULING_BACKGROUND;

    if (layerRange) {
        view.drawLayersOfPage(*layerRange, page, this->cr, true /* dont render eraseable */, flags);
    } else {
        view.drawPage(page, this->cr, true /* dont render eraseable */, flags);
    }

    if (!freeSurface(output)) {
        // could not create this file...
        this->lastError = _("Error save image #2");
        return PageResult::NOT_WRITTEN;
    }
    return PageResult::WRITTEN;
}

auto ImageExport::getPagesToExport() const -> std::vector<std::pair<size_t, size_t>> {
    size_t count = 0;
    {
        std::shared_lock lock(*doc);
        count = doc->getPageCount();
    }

    const bool onePage = ((this->exportRange.size() == 1) && (this->exportRange[0].first == this->exportRange[0].last));

    std::vector<char> selectedPages(count, 0);
    for (PageRangeEntry const& e: this->exportRange) {
        for (size_t x = e.first; x <= e.last && x < count; x++) {
            selectedPages[x] = true;
        }
    }

    std::vector<std::pair<size_t, size_t>> pages;
    for (size_t i = 0; i < count; i++) {
        if (selectedPages[i]) {
            pages.emplace_back(i, onePage ? SINGLE_PAGE : i + 1);
        }
    }
    return pages;
}

auto ImageExport::getOutputFiles() const -> std::vector<fs::path> {
    std::vector<fs::path> files;
    for (const auto& [page, number]: getPagesToExport()) {
        files.push_back(getFilenameWithNumber(number));
    }
    return files;
}

/**
 * @brief Create one Graphics file per page
 * @param stateListener A listener to track the export progress
 */
void ImageExport::exportGraphics(ProgressListener* stateListener) {
    // Each page is locked on its own (exportImagePage): the canvas takes input meanwhile
    const auto pages = getPagesToExport();

    // All names before the first file, so that a refused export writes nothing
    {
        std::shared_lock lock(*doc);
        for (const auto& [page, number]: pages) {
            this->lastError = xoj::exporting::refusalToExport(*doc, getFilenameWithNumber(number));
            if (!this->lastError.empty()) {
                return;
            }
        }
    }

    stateListener->setMaximumState(pages.size());

    DocumentView view;
    size_t current = 0;

    // All files are written before the first is replaced, and all are replaced or none
    xoj::util::ReplacementSet files;
    for (const auto& [page, number]: pages) {
        if (stateListener->isCancelled()) {
            break;
        }
        // lastError may hold what an earlier page has to tell: it is only written upon a failure
        if (const std::string error = files.add(getFilenameWithNumber(number)); !error.empty()) {
            this->lastError = stateListener->isCancelled() ? std::string{} : error;
            return;
        }
        const PageResult result = exportImagePage(page, files.lastPath(), view);
        if (result == PageResult::NOT_WRITTEN) {
            if (stateListener->isCancelled()) {
                this->lastError.clear();
            }
            return;
        }
        if (result == PageResult::MISSING) {
            files.removeLast();  // Gone meanwhile: the others are written all the same
        }
        ++current;
        stateListener->setCurrentState(current, FS(_F("page {1} of {2}") % current % pages.size()));
    }
    if (stateListener->isCancelled()) {
        this->lastError.clear();  // Nothing is replaced, so there is nothing to tell
        return;
    }
    for (const auto& [page, number]: pages) {
        if (std::string refusal = stateListener->refusalToReplace(getFilenameWithNumber(number)); !refusal.empty()) {
            this->lastError = std::move(refusal);
            return;
        }
    }
    if (const std::string error = files.commit(); !error.empty()) {
        this->lastError = error;
    } else {
        stateListener->markWritten();
    }
}
