#include "PdfPageDrawing.h"

#include <shared_mutex>  // for shared_lock

#include "control/PdfCache.h"  // for PdfCache
#include "model/Document.h"    // for Document
#include "pdf/base/XojPdfDocument.h"  // for XojPdfDocument

/// So often the page may get another background during the render
constexpr int MAX_RENDERS = 3;

bool xoj::drawWithPdf(const Document& doc, const std::shared_ptr<PdfCache>& cacheOfView, xoj::view::PdfPart& part,
                      const std::function<std::optional<xoj::view::PdfPartRequest>()>& needed,
                      const std::function<void()>& draw,
                      const std::function<bool(const std::function<void()>&)>& outside) {
    std::shared_ptr<PdfCache> first;  // If the document has got its first PDF, and the view no cache yet
    for (int renders = 0;; ++renders) {
        std::optional<xoj::view::PdfPartRequest> request;
        XojPdfDocument pdf;
        {
            std::shared_lock lock(doc);
            request = needed();
            pdf = doc.getPdfDocument();
            if (request && !cacheOfView && !first && doc.getPdfPageCount() > 0) {
                first = std::make_shared<PdfCache>(pdf, nullptr);
            }
            const auto& cache = first ? first : cacheOfView;
            if (request && cache) {
                cache->setDocument(pdf);
            }
            if (request && !part.isOf(pdf)) {
                part = {};
            }
            if (request && !part.fits(*request) && cache) {
                part = cache->findPart(*request);
            }
            if (!request || part.fits(*request)) {
                draw();
                return true;
            }
        }
        if (renders == MAX_RENDERS) {
            return false;
        }
        const auto& cache = first ? first : cacheOfView;
        if (!cache) {
            part = xoj::view::PdfPart(*request, nullptr, pdf);
            continue;
        }
        const auto render = [&part, &request, hold = cache] { part = hold->getPart(*request); };
        if (!outside) {
            render();
        } else if (!outside(render)) {
            return false;
        }
    }
}
