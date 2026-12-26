/*
 * Xournal++
 *
 * The commands on whole pages: insert, duplicate, delete, move, turn and resize, paper color, PDF pages
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <string>   // for string
#include <vector>   // for vector

#include "model/PageRef.h"  // for PageRef
#include "util/Color.h"     // for Color

#include "filesystem.h"  // for path

class Document;
class DocumentHandler;
class PageNavigation;
class UndoRedoHandler;

namespace xoj {
struct PageChange;
}  // namespace xoj

/**
 * Page numbers are 0-based. The commands take the pages they work on; selectedPages() says which ones the user means.
 */
class PageController final {
public:
    /// `events` tells the listeners of the document about the changes
    PageController(Document& doc, UndoRedoHandler& undoRedo, DocumentHandler& events, PageNavigation& view);

    /// The pages the user means: those chosen in the list of pages, or else the current one. Sorted.
    std::vector<size_t> selectedPages() const;

    /// Disable / enable the actions which move between pages or change them
    void updatePageActions();
    /// Disables the paper color action on a page whose background has no color of its own
    void updateBackgroundSizeButton();

    void insertPage(const PageRef& page, size_t position, bool shouldScrollToPage = true);
    /// Inserts a page which shows this page (0-based) of the document's PDF. Does nothing if there is none.
    void insertPageOfPdf(size_t pdfPage, size_t position);
    /// Inserts the given pages (0-based) of a PDF file at the given position. Returns an error message, empty upon
    /// success.
    std::string insertPdfPages(const fs::path& file, const std::vector<size_t>& pdfPages, size_t position);
    /// Appends the pages of the PDF after the last one which the document shows
    void appendNewPdfPages();

    void duplicatePages(const std::vector<size_t>& pages);

    /// Deletes these pages (as selectedPages() gives them), unless none would be left, and shows the place of the first
    void deletePages(const std::vector<size_t>& pages);
    /// Deletes these pages (in any order) as one undo step, and stays on the current page if that is not one of them.
    /// Deletes nothing and returns false if a page does not exist or none would be left.
    bool deletePagesStayingPut(std::vector<size_t> pages);

    /// Moves sortedOldIndices as a contiguous block to before insertBeforeIndex with a single undo action.
    void movePages(std::vector<size_t> sortedOldIndices, size_t insertBeforeIndex);
    /// Takes sorted pages, as selectedPages() gives them
    void movePagesTowardsBeginning(const std::vector<size_t>& pages);
    void movePagesTowardsEnd(const std::vector<size_t>& pages);

    /// Rotates whole pages: background, annotations and page format
    /// @param degreesCW 90, 180 or 270
    void rotatePages(const std::vector<size_t>& pages, int degreesCW);
    /// Turns and resizes pages, as one undo step. Tells the user if it does not work.
    void transformPages(const std::vector<size_t>& pages, const xoj::PageChange& change);

    /// Gives the page the color, as an undo step, if it is still in the document
    void setBackgroundColor(const PageRef& page, Color color);

private:
    PageRef currentPage() const;
    /// Removes these pages, given in ascending order, and records that as one undo step
    void removePages(const std::vector<size_t>& pages);
    /// Updates the view after removePages() and shows the page
    void showPageAfterDelete(size_t page);

    Document& doc;
    UndoRedoHandler& undoRedo;
    DocumentHandler& events;
    PageNavigation& view;
};
