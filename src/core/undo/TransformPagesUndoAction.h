/*
 * Xournal++
 *
 * Turns and resizes whole pages: background, annotations and page format
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>   // for string
#include <utility>  // for pair
#include <vector>   // for vector

#include "model/BackgroundImage.h"  // for BackgroundImage
#include "model/Element.h"          // for Element
#include "model/PageRef.h"          // for PageRef
#include "model/PageTransform.h"    // for PageChange, PageTransform, PageSize

#include "PdfEditRecord.h"  // for PdfEditRecord
#include "UndoAction.h"     // for UndoAction

class Control;
class DocumentWrite;

class TransformPagesUndoAction: public UndoAction {
public:
    /// Does not change anything yet: redo() does. Pages that would stay as they are, are left out.
    TransformPagesUndoAction(const std::vector<PageRef>& pages, const xoj::PageChange& change);
    ~TransformPagesUndoAction() override = default;

public:
    /// Upon failure, the document is unchanged and getErrorMessage() tells why
    bool takeBack(const DocumentWrite& write) override;
    bool repeat(const DocumentWrite& write) override;
    void tell(Control* control) override;
    std::vector<PageRef> getPages() override;
    std::string getText() override;

    /// Whether there is nothing to change
    bool empty() const;
    const std::string& getErrorMessage() const;

private:
    struct Entry {
        PageRef page;
        xoj::PageTransform transform;
        xoj::PageSize originalSize;

        // Known once the pages have been transformed for the first time
        size_t originalPdfPage = 0;
        /// Another one if other pages show the same PDF page: this page then gets a copy, so that the others stay
        size_t newPdfPage = 0;
        /// Kept, so that undo brings back the very same image
        BackgroundImage originalImage{};
        BackgroundImage newImage{};
        /// Calculating backwards would not give the same numbers
        std::vector<std::pair<Element*, ElementGeometryPtr>> annotations{};
    };

    bool apply(const DocumentWrite& write, bool forward);
    /// Transforms the PDF pages. Upon failure, the document is unchanged.
    bool editPdf(const DocumentWrite& write);
    void transformAnnotations(Entry& entry);

    std::vector<Entry> pages;
    bool withAnnotations;
    bool performed = false;
    PdfEditRecord pdfEdit;
    std::string errorMessage;

    // What the last takeBack() or repeat() has changed
    bool pdfChanged = false;
    std::vector<size_t> resized;  ///< the numbers of the pages
};
