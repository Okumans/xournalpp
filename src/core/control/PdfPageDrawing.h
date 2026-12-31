/*
 * Xournal++
 *
 * Draws a page without keeping the document locked while its PDF is rendered
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <memory>      // for shared_ptr
#include <optional>    // for optional

#include "view/PdfPart.h"  // for PdfPart, PdfPartRequest

class Document;
class PdfCache;

namespace xoj {
/**
 * Renders what is needed of the PDF, which may take seconds, and then draws. The document is locked for `needed` and
 * `draw`, but never while a page of the PDF is rendered: whoever edits would wait for it. What is cached is drawn at
 * once, and so is a page without a PDF.
 *
 * Order of the locks. Whoever has one of them may only wait for those after it:
 *  1. the mutex of a lane of the scheduler, which a job has as long as it runs, or that of a LeavableThread. It is
 *     given back during the render: what was drawn for may be deleted then
 *  2. the document
 *  3. the PDF library: the mutex of a PopplerGlibDocument. The UI thread asks it for small things (a page, its links)
 *     with the document locked, and waits then if a page of that PDF is being rendered. No other thread may do that, as
 *     the UI thread would wait for the document, except for an export and a print: they keep the document locked for
 *     each page, also while its PDF is drawn. An edit waits for that page. To copy, compare or let go of a PDF or a
 *     page of it nobody needs this mutex, and neither to ask how many pages it has
 *  4. the mutexes of the caches and buffers: PdfCache, XournalView::cacheMutex, XojPageView::drawingMutex. Nobody waits
 *     for the document or the library with one of them
 *
 * An edit may have given the document another PDF, and the cache is told only after it: it gets the PDF of the document
 * here, or a page which is only in the new one would be taken for missing.
 *
 * @param cacheOfView null if the document had no PDF
 * @param part is used if it fits, and is afterwards what was drawn with. To be given to the DocumentView
 * @param needed the PDF which `draw` is going to need, nullopt for none
 * @param outside runs the render it is given, and returns false if what is drawn for is gone meanwhile. Nothing of the
 * document, the cache, `needed` or `draw` is used then
 * @return false if nothing was drawn, as `outside` has returned false, or as the page got another background again and
 * again. What was seen before is to be kept: each change of a background asks for another render
 */
[[nodiscard]] bool drawWithPdf(const Document& doc, const std::shared_ptr<PdfCache>& cacheOfView,
                               xoj::view::PdfPart& part,
                               const std::function<std::optional<xoj::view::PdfPartRequest>()>& needed,
                               const std::function<void()>& draw,
                               const std::function<bool(const std::function<void()>&)>& outside = {});
}  // namespace xoj
