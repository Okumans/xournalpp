/*
 * Xournal++
 *
 * Rotates whole pages: background, annotations and page format
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>   // for size_t
#include <optional>  // for optional
#include <string>    // for string
#include <vector>    // for vector

#include "model/BackgroundImage.h"  // for BackgroundImage
#include "model/PageRef.h"          // for PageRef

#include "UndoAction.h"  // for UndoAction

class Control;
class Document;

class RotatePagesUndoAction: public UndoAction {
public:
    /// Does not rotate anything yet: redo() does
    /// @param degreesCW 90, 180 or 270
    RotatePagesUndoAction(std::vector<PageRef> pages, int degreesCW);
    ~RotatePagesUndoAction() override = default;

public:
    /// Upon failure, the document is unchanged and getErrorMessage() tells why
    bool undo(Control* control) override;
    bool redo(Control* control) override;
    std::vector<PageRef> getPages() override;
    std::string getText() override;

    const std::string& getErrorMessage() const;

private:
    struct RotatedPage {
        PageRef page;
        /// The PDF page before and after. They differ if other pages show the same PDF page: this page then gets a
        /// rotated copy, so that the others do not turn along. No value: not a PDF page, or not rotated yet.
        std::optional<size_t> originalPdfPage;
        std::optional<size_t> rotatedPdfPage;
        /// Kept, so that undo brings back the very same image
        BackgroundImage originalImage;
        BackgroundImage rotatedImage;
    };

    bool apply(Control* control, bool forward);
    /// Rotates the PDF pages. Upon failure, the document is unchanged.
    bool applyToPdf(Document& doc, bool forward);

    std::vector<RotatedPage> pages;
    int degreesCW;
    std::string errorMessage;
};
