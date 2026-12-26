/*
 * Xournal++
 *
 * Handles text search on a PDF page and in Xournal Texts
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string
#include <vector>  // for vector

#include "model/OverlayBase.h"
#include "model/PageRef.h"        // for PageRef
#include "model/Point.h"          // for Point
#include "pdf/base/XojPdfPage.h"  // for XojPdfPageSPtr, XojPdfRectangle
#include "util/DispatchPool.h"

class Document;

namespace xoj::view {
class OverlayView;
class Repaintable;
class SearchResultView;
};  // namespace xoj::view

class SearchControl: public OverlayBase {
public:
    SearchControl(const PageRef& page, Document* doc);
    virtual ~SearchControl();

    bool search(const std::string& text, size_t index, size_t* occurrences, XojPdfRectangle* UpperMostMatch);

    /// The page has changed: what was found may be somewhere else now. The next search() looks again
    void forget();

    /// Looks for the same text once more and keeps the marked match. False if no text is searched for
    bool refresh();

    const std::vector<XojPdfRectangle>& getResults() const { return results; }

    const XojPdfRectangle* getHighlightRect() const {
        return highlighted > 0 && highlighted <= results.size() ? &results[highlighted - 1] : nullptr;
    }

    const std::shared_ptr<xoj::util::DispatchPool<xoj::view::SearchResultView>>& getViewPool() const {
        return viewPool;
    }

private:
    PageRef page;
    Document* doc;
    std::string currentText;
    size_t searchedPdfPage = 0;
    size_t highlighted = 0;  ///< Which match is marked, counting from 1. 0: none
    bool stale = false;      ///< The page changed since `results` were found

    /// The matches of `currentText` on the page as it is now
    void find();

    std::vector<XojPdfRectangle> results;
    std::shared_ptr<xoj::util::DispatchPool<xoj::view::SearchResultView>> viewPool;
};
