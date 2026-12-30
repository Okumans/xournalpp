#include "PdfCache.h"

#include <algorithm>  // for max
#include <cmath>      // for ceil, abs
#include <cstdio>     // for size_t
#include <memory>     // for shared_ptr, __shared_ptr_access
#include <string>     // for string
#include <utility>    // for move

#include <glib.h>  // for g_warning

#include "control/settings/Settings.h"  // for Settings
#include "pdf/base/XojPdfDocument.h"    // for XojPdfDocument
#include "util/Assert.h"                // for xoj_assert
#include "util/Range.h"                 // for Range
#include "util/i18n.h"                  // for _
#include "util/safe_casts.h"            // for as_unsigned
#include "view/Mask.h"                  // for Mask
#include "view/RenderPlan.h"            // for WHOLE_PAGE_PIXELS, coversArea, withMargin

class PdfCacheEntry {
public:
    PdfCacheEntry(size_t pdfPageNo, bool whole, XojPdfPageSPtr popplerPage, xoj::view::Mask&& buffer):
            pdfPageNo(pdfPageNo),
            whole(whole),
            popplerPage(std::move(popplerPage)),
            buffer(std::forward<xoj::view::Mask>(buffer)) {}

    ~PdfCacheEntry() = default;

    Range pageRange() const { return Range(0, 0, popplerPage->getWidth(), popplerPage->getHeight()); }

    size_t pdfPageNo;
    bool whole;
    XojPdfPageSPtr popplerPage;
    xoj::view::Mask buffer;
};

static double getPercentZoomChange(double oldZoom, double newZoom) {
    double averagedZoom = (oldZoom + newZoom) / 2.0;
    return std::abs(oldZoom - newZoom) * 100.0 / averagedZoom;
}

PdfCache::PdfCache(const XojPdfDocument& doc, Settings* settings):
        pdfDocument(std::make_shared<const XojPdfDocument>(doc)) {
    updateSettings(settings);
}

PdfCache::~PdfCache() = default;

void PdfCache::setRefreshThresholdLocked(double threshold) { this->zoomRefreshThreshold = threshold; }

void PdfCache::setRefreshThreshold(double threshold) {
    std::lock_guard lock(this->cacheMutex);
    setRefreshThresholdLocked(threshold);
}

void PdfCache::eraseEntryLocked(std::list<std::shared_ptr<const PdfCacheEntry>>::iterator it) {
    this->currentBytes -= (*it)->buffer.getEstimatedMemoryBytes();
    this->pageIndex.erase({(*it)->pdfPageNo, (*it)->whole});
    this->data.erase(it);
}

void PdfCache::setMaxSizeLocked(size_t newSize) {
    this->maxSize = newSize;
    while (this->data.size() > this->maxSize) {
        eraseEntryLocked(std::prev(this->data.end()));
    }
}

void PdfCache::setMaxSize(size_t newSize) {
    std::lock_guard lock(this->cacheMutex);
    setMaxSizeLocked(newSize);
}

void PdfCache::setMaxBytesLocked(size_t newMaxBytes) {
    this->maxBytes = newMaxBytes;
    while (this->data.size() > 1 && this->currentBytes > this->maxBytes) {
        eraseEntryLocked(std::prev(this->data.end()));
    }
}

void PdfCache::setMaxBytes(size_t newMaxBytes) {
    std::lock_guard lock(this->cacheMutex);
    setMaxBytesLocked(newMaxBytes);
}

void PdfCache::setMinimumRenderZoom(double minimumZoom) {
    std::lock_guard lock(this->cacheMutex);
    this->minimumRenderZoom = minimumZoom;
}

void PdfCache::updateSettings(Settings* settings) {
    if (settings) {
        std::lock_guard lock(this->cacheMutex);
        setMaxSizeLocked(as_unsigned(settings->getPdfPageCacheSize()));
        setRefreshThresholdLocked(settings->getPDFPageRerenderThreshold());
    }
}

void PdfCache::setDocument(const XojPdfDocument& doc) {
    // Copied, and the old one released, without the mutex: both wait for the PDF library
    auto document = std::make_shared<const XojPdfDocument>(doc);
    std::lock_guard lock(this->cacheMutex);
    this->data.clear();
    this->pageIndex.clear();
    this->currentBytes = 0;
    this->pdfDocument.swap(document);
}

void PdfCache::evictAllExcept(const std::unordered_set<size_t>& retainedPdfPages) {
    std::lock_guard lock(this->cacheMutex);
    for (auto it = this->data.begin(); it != this->data.end();) {
        xoj_assert(*it);
        const auto cur = it++;
        if (retainedPdfPages.find((*cur)->pdfPageNo) == retainedPdfPages.end()) {
            eraseEntryLocked(cur);
        }
    }
}

size_t PdfCache::getCurrentBytes() const {
    std::lock_guard lock(this->cacheMutex);
    return this->currentBytes;
}

size_t PdfCache::getEntryCount() const {
    std::lock_guard lock(this->cacheMutex);
    return this->data.size();
}

std::optional<double> PdfCache::getCachedZoom(size_t pdfPageNo) const {
    std::lock_guard lock(this->cacheMutex);
    for (const bool whole: {true, false}) {
        if (const auto it = this->pageIndex.find({pdfPageNo, whole}); it != this->pageIndex.end()) {
            return (*(it->second))->buffer.getZoom();
        }
    }
    return std::nullopt;
}

auto PdfCache::lookupLocked(const EntryKey& key) -> std::shared_ptr<const PdfCacheEntry> {
    const auto idxIt = this->pageIndex.find(key);
    if (idxIt == this->pageIndex.end()) {
        return nullptr;
    }

    auto listIt = idxIt->second;
    if (listIt != this->data.begin()) {
        this->data.splice(this->data.begin(), this->data, listIt);
    }
    return *listIt;
}

auto PdfCache::cacheLocked(const EntryKey& key, XojPdfPageSPtr popplerPage, xoj::view::Mask&& buffer)
        -> std::shared_ptr<const PdfCacheEntry> {
    xoj_assert(this->maxSize > 0);
    xoj_assert(popplerPage);

    if (const auto existingIt = this->pageIndex.find(key); existingIt != this->pageIndex.end()) {
        eraseEntryLocked(existingIt->second);
    }

    const size_t bufferBytes = buffer.getEstimatedMemoryBytes();
    while (!this->data.empty() &&
           (this->data.size() >= this->maxSize || this->currentBytes + bufferBytes > this->maxBytes)) {
        eraseEntryLocked(std::prev(this->data.end()));
    }

    auto entry = std::make_shared<const PdfCacheEntry>(key.pdfPageNo, key.whole, std::move(popplerPage),
                                                       std::forward<xoj::view::Mask>(buffer));
    this->data.emplace_front(entry);
    this->pageIndex.emplace(key, this->data.begin());
    this->currentBytes += bufferBytes;

    return entry;
}

void PdfCache::render(cairo_t* cr, size_t pdfPageNo, double zoom, double pageWidth, double pageHeight) {
    std::shared_ptr<const PdfCacheEntry> cacheResult;
    double desiredRenderZoom = zoom;
    Range clip;
    cairo_clip_extents(cr, &clip.minX, &clip.minY, &clip.maxX, &clip.maxY);
    bool whole = true;
    XojPdfPageSPtr popplerPage;
    std::shared_ptr<const XojPdfDocument> document;

    {
        std::lock_guard lock(this->cacheMutex);
        document = this->pdfDocument;
        desiredRenderZoom = std::max(zoom, this->minimumRenderZoom);
        whole = pageWidth * pageHeight * desiredRenderZoom * desiredRenderZoom <= xoj::view::WHOLE_PAGE_PIXELS ||
                xoj::view::coversArea(clip, Range(0, 0, pageWidth, pageHeight));
        // A whole page which is fine enough serves the part too
        for (const bool wholeEntry: {whole, true}) {
            cacheResult = lookupLocked({pdfPageNo, wholeEntry});
            if (!cacheResult) {
                continue;
            }
            popplerPage = cacheResult->popplerPage;
            // If we do have a cached result, check whether its resolution is too low (zoom-in) or bloated (zoom-out)
            const double cachedZoom = cacheResult->buffer.getZoom();
            const size_t entryBytes = cacheResult->buffer.getEstimatedMemoryBytes();
            // Of a part, scaled borders would show; and it is no larger than what is shown of it
            const bool upscaleNeeded = desiredRenderZoom > cachedZoom &&
                                       getPercentZoomChange(cachedZoom, desiredRenderZoom) > this->zoomRefreshThreshold;
            const bool downscaleNeeded = cachedZoom > desiredRenderZoom * 2.0 && entryBytes > this->maxBytes / 4;
            const Range shown = xoj::view::withMargin(cacheResult->buffer.getExtent(), 1, cachedZoom);
            const bool usable = cacheResult->whole ?
                                        !upscaleNeeded && !downscaleNeeded :
                                        cachedZoom == desiredRenderZoom &&
                                                xoj::view::coversArea(shown, clip.intersect(cacheResult->pageRange()));
            if (usable) {
                break;
            }
            cacheResult.reset();
        }
    }

    if (cacheResult) {
        cacheResult->buffer.paintTo(cr);
        return;
    }

    // Perform Poppler page fetch and rasterization completely outside cacheMutex
    if (!popplerPage) {
        popplerPage = document->getPage(pdfPageNo);
    }
    if (!popplerPage) {
        g_warning("PdfCache::render Could not get the pdf page %zu from the document", pdfPageNo);
        renderMissingPdfPage(cr, pageWidth, pageHeight);
        return;
    }

    // desiredRenderZoom already includes the target device scale. Inheriting it
    // again would allocate four times as many pixels on a 2x display.
    const Range pdfPageRange(0, 0, popplerPage->getWidth(), popplerPage->getHeight());
    const Range rendered = whole ? pdfPageRange : clip.intersect(pdfPageRange);
    if (!rendered.isValid()) {
        return;  // The clip leaves nothing of the page
    }
    xoj::view::Mask buffer(1, rendered, desiredRenderZoom, CAIRO_CONTENT_COLOR_ALPHA);
    popplerPage->render(buffer.get());

    std::shared_ptr<const PdfCacheEntry> entryToPaint;
    {
        std::lock_guard lock(this->cacheMutex);
        // Not kept if the document was replaced meanwhile: it would be shown as the page of the new one
        if (this->maxSize > 0 && document == this->pdfDocument) {
            entryToPaint = cacheLocked({pdfPageNo, whole}, std::move(popplerPage), std::move(buffer));
        }
    }

    if (entryToPaint) {
        entryToPaint->buffer.paintTo(cr);
    } else {
        buffer.paintTo(cr);
    }
}

void PdfCache::renderMissingPdfPage(cairo_t* cr, double pageWidth, double pageHeight) {
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 26);

    cairo_set_source_rgb(cr, 0.8, 0.8, 0.8);

    cairo_text_extents_t extents = {0};
    std::string strMissing = _("PDF background missing");

    cairo_text_extents(cr, strMissing.c_str(), &extents);
    cairo_move_to(cr, pageWidth / 2 - extents.width / 2, pageHeight / 2 - extents.height / 2);
    cairo_text_path(cr, strMissing.c_str());
}
