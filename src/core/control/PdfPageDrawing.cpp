#include "PdfPageDrawing.h"

#include <shared_mutex>  // for shared_lock

#include "control/PdfCache.h"  // for PdfCache
#include "model/Document.h"    // for Document

/// So often the page may get another background during the render
constexpr int MAX_RENDERS = 3;

bool xoj::drawWithPdf(const Document& doc, const std::shared_ptr<PdfCache>& cache, xoj::view::PdfPart& part,
                      const std::function<std::optional<xoj::view::PdfPartRequest>()>& needed,
                      const std::function<void()>& draw,
                      const std::function<bool(const std::function<void()>&)>& outside) {
    for (int renders = 0;; ++renders) {
        std::optional<xoj::view::PdfPartRequest> request;
        {
            std::shared_lock lock(doc);
            request = needed();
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
        if (!cache) {
            part = xoj::view::PdfPart(*request, nullptr);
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
