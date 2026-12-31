#include "PdfCache.h"

#include <algorithm>  // for max
#include <cmath>      // for ceil, abs
#include <cstdio>     // for size_t
#include <memory>     // for shared_ptr, __shared_ptr_access
#include <utility>    // for move

#include <glib.h>  // for g_warning

#include "control/settings/Settings.h"  // for Settings
#include "pdf/base/XojPdfDocument.h"    // for XojPdfDocument
#include "util/Assert.h"                // for xoj_assert
#include "util/Range.h"                 // for Range
#include "util/safe_casts.h"            // for as_unsigned
#include "view/Mask.h"                  // for Mask
#include "view/RenderPlan.h"            // for WHOLE_PAGE_PIXELS, coversArea, withMargin

class PdfCacheEntry {
public:
    PdfCacheEntry(size_t pdfPageNo, bool whole, const Range& pageRange, xoj::view::Mask&& buffer):
            pdfPageNo(pdfPageNo), whole(whole), pageRange(pageRange), buffer(std::forward<xoj::view::Mask>(buffer)) {}

    ~PdfCacheEntry() = default;

    size_t pdfPageNo;
    bool whole;
    /// The PDF page itself is not kept: asking it waits for the PDF library. That must not happen with the mutex of the
    /// cache, for which the UI thread waits
    Range pageRange;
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

bool PdfCache::setDocument(const XojPdfDocument& doc) {
    std::shared_ptr<const XojPdfDocument> document;  // The old one is let go of when the mutex is free
    std::lock_guard lock(this->cacheMutex);
    if (*this->pdfDocument == doc) {
        return false;
    }
    document = std::make_shared<const XojPdfDocument>(doc);
    this->data.clear();
    this->pageIndex.clear();
    this->currentBytes = 0;
    this->pdfDocument.swap(document);
    return true;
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

auto PdfCache::cacheLocked(const EntryKey& key, const Range& pageRange, xoj::view::Mask&& buffer)
        -> std::shared_ptr<const PdfCacheEntry> {
    xoj_assert(this->maxSize > 0);

    if (const auto existingIt = this->pageIndex.find(key); existingIt != this->pageIndex.end()) {
        eraseEntryLocked(existingIt->second);
    }

    const size_t bufferBytes = buffer.getEstimatedMemoryBytes();
    while (!this->data.empty() &&
           (this->data.size() >= this->maxSize || this->currentBytes + bufferBytes > this->maxBytes)) {
        eraseEntryLocked(std::prev(this->data.end()));
    }

    auto entry = std::make_shared<const PdfCacheEntry>(key.pdfPageNo, key.whole, pageRange,
                                                       std::forward<xoj::view::Mask>(buffer));
    this->data.emplace_front(entry);
    this->pageIndex.emplace(key, this->data.begin());
    this->currentBytes += bufferBytes;

    return entry;
}

static xoj::view::PdfPart partOf(const xoj::view::PdfPartRequest& request,
                                 const std::shared_ptr<const PdfCacheEntry>& entry, const XojPdfDocument& pdf) {
    return {request, std::shared_ptr<const xoj::view::Mask>(entry, &entry->buffer), pdf};
}

bool PdfCache::isWholeLocked(const xoj::view::PdfPartRequest& r) const {
    const double renderZoom = std::max(r.zoom, this->minimumRenderZoom);
    return r.pageWidth * r.pageHeight * renderZoom * renderZoom <= xoj::view::WHOLE_PAGE_PIXELS ||
           xoj::view::coversArea(r.clip, Range(0, 0, r.pageWidth, r.pageHeight));
}

auto PdfCache::findPart(const xoj::view::PdfPartRequest& request) -> xoj::view::PdfPart {
    std::lock_guard lock(this->cacheMutex);
    const double desiredRenderZoom = std::max(request.zoom, this->minimumRenderZoom);
    // A whole page which is fine enough serves the part too
    for (const bool wholeEntry: {isWholeLocked(request), true}) {
        const auto entry = lookupLocked({request.pdfPageNo, wholeEntry});
        if (!entry) {
            continue;
        }
        // If we do have a cached result, check whether its resolution is too low (zoom-in) or bloated (zoom-out)
        const double cachedZoom = entry->buffer.getZoom();
        const size_t entryBytes = entry->buffer.getEstimatedMemoryBytes();
        // Of a part, scaled borders would show; and it is no larger than what is shown of it
        const bool upscaleNeeded = desiredRenderZoom > cachedZoom &&
                                   getPercentZoomChange(cachedZoom, desiredRenderZoom) > this->zoomRefreshThreshold;
        const bool downscaleNeeded = cachedZoom > desiredRenderZoom * 2.0 && entryBytes > this->maxBytes / 4;
        const Range shown = xoj::view::withMargin(entry->buffer.getExtent(), 1, cachedZoom);
        const bool usable = entry->whole ?
                                    !upscaleNeeded && !downscaleNeeded :
                                    cachedZoom == desiredRenderZoom &&
                                            xoj::view::coversArea(shown, request.clip.intersect(entry->pageRange));
        if (usable) {
            return partOf(request, entry, *this->pdfDocument);
        }
    }
    return {};
}

auto PdfCache::getPart(const xoj::view::PdfPartRequest& request) -> xoj::view::PdfPart {
    if (auto cached = findPart(request); cached.fits(request)) {
        return cached;
    }
    std::shared_ptr<const XojPdfDocument> document;
    double renderZoom = 1.0;
    bool whole = true;
    {
        std::lock_guard lock(this->cacheMutex);
        document = this->pdfDocument;
        renderZoom = std::max(request.zoom, this->minimumRenderZoom);
        whole = isWholeLocked(request);
    }

    // Perform Poppler page fetch and rasterization completely outside cacheMutex
    const XojPdfPageSPtr popplerPage = document->getPage(request.pdfPageNo);
    if (!popplerPage) {
        g_warning("PdfCache::getPart Could not get the pdf page %zu from the document", request.pdfPageNo);
        return {request, nullptr, *document};
    }

    // renderZoom already includes the target device scale. Inheriting it
    // again would allocate four times as many pixels on a 2x display.
    const Range pdfPageRange(0, 0, popplerPage->getWidth(), popplerPage->getHeight());
    const Range rendered = whole ? pdfPageRange : request.clip.intersect(pdfPageRange);
    if (!rendered.isValid()) {
        return {request, std::make_shared<const xoj::view::Mask>(), *document};  // The clip leaves nothing of the page
    }
    xoj::view::Mask buffer(1, rendered, renderZoom, CAIRO_CONTENT_COLOR_ALPHA);
    popplerPage->render(buffer.get());

    std::lock_guard lock(this->cacheMutex);
    // Not kept if the document was replaced meanwhile: it would be shown as the page of the new one
    if (this->maxSize > 0 && document == this->pdfDocument) {
        return partOf(request, cacheLocked({request.pdfPageNo, whole}, pdfPageRange, std::move(buffer)), *document);
    }
    return {request, std::make_shared<const xoj::view::Mask>(std::move(buffer)), *document};
}
