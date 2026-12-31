/*
 * Xournal++
 *
 * Caches PDF backgrounds for faster repaint
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <list>     // for list
#include <map>      // for map
#include <memory>   // for shared_ptr
#include <mutex>    // for mutex
#include <optional>
#include <unordered_set>

#include "pdf/base/XojPdfDocument.h"  // for XojPdfDocument
#include "util/Range.h"               // for Range
#include "view/PdfPart.h"             // for PdfPart, PdfPartRequest

namespace xoj::view {
class Mask;
};

class PdfCacheEntry;
class Settings;

class PdfCache {
public:
    PdfCache(const XojPdfDocument& doc, Settings* settings);
    virtual ~PdfCache();

private:
    PdfCache(const PdfCache& cache);
    void operator=(const PdfCache& cache);

public:
    /**
     * @brief The picture, if it is cached. Never waits for the PDF library. Else a part which fits nothing
     */
    xoj::view::PdfPart findPart(const xoj::view::PdfPartRequest& request);
    /**
     * @brief The picture of a page of the PDF, rendered if it is not cached. That may take long: the caller must not
     * have the document locked, see xoj::drawWithPdf().
     *
     * Of a page which is large at this zoom (see xoj::view::WHOLE_PAGE_PIXELS), only the clip is rendered and kept.
     */
    xoj::view::PdfPart getPart(const xoj::view::PdfPartRequest& request);

public:
    /**
     * @brief Set the maximum tolerable zoom difference, as a percentage.
     *
     * @param threshold is the minimum percent-difference between the zoom value at
     *  which the cached version of the page was rendered and the current zoom,
     *  for which the page will be re-cached while zooming.
     */
    void setRefreshThreshold(double percentDifference);

    void setMaxSize(size_t newSize);
    void setMaxBytes(size_t newMaxBytes);
    void setMinimumRenderZoom(double minimumZoom);

    void updateSettings(Settings* settings);
    /// @return false if it is the one of the cache already, which then keeps what it has
    bool setDocument(const XojPdfDocument& doc);

    /**
     * @brief Remove cached renderings for PDF pages that are not retained.
     */
    void evictAllExcept(const std::unordered_set<size_t>& retainedPdfPages);

    size_t getCurrentBytes() const;
    size_t getEntryCount() const;
    std::optional<double> getCachedZoom(size_t pdfPageNo) const;

private:
    /// A page may be cached as a whole, and besides in part, more finely
    struct EntryKey {
        size_t pdfPageNo;
        bool whole;
        bool operator<(const EntryKey& o) const {
            return pdfPageNo != o.pdfPageNo ? pdfPageNo < o.pdfPageNo : whole < o.whole;
        }
    };

    void setRefreshThresholdLocked(double percentDifference);
    void setMaxSizeLocked(size_t newSize);
    void setMaxBytesLocked(size_t newMaxBytes);
    /// Of a large page only the part which is drawn is rendered
    bool isWholeLocked(const xoj::view::PdfPartRequest& request) const;
    void eraseEntryLocked(std::list<std::shared_ptr<const PdfCacheEntry>>::iterator it);

    /**
     * @brief Look up a cache entry and promote it to MRU.
     */
    std::shared_ptr<const PdfCacheEntry> lookupLocked(const EntryKey& key);
    /**
     * @brief Push a cache entry
     */
    std::shared_ptr<const PdfCacheEntry> cacheLocked(const EntryKey& key, const Range& pageRange,
                                                     xoj::view::Mask&& buffer);

private:
    /// Replaced as a whole by setDocument(), never changed: a running render keeps the one it started with
    std::shared_ptr<const XojPdfDocument> pdfDocument;

    mutable std::mutex cacheMutex;

    std::list<std::shared_ptr<const PdfCacheEntry>> data;
    std::map<EntryKey, std::list<std::shared_ptr<const PdfCacheEntry>>::iterator> pageIndex;
    size_t maxSize = 0;
    size_t currentBytes = 0;
    size_t maxBytes = 128U * 1024U * 1024U;

    double zoomRefreshThreshold = 0.0;
    double minimumRenderZoom = 1.0;
};
