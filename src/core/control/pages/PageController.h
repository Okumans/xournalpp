/*
 * Xournal++
 *
 * The commands on whole pages: insert, duplicate, delete, move, turn and resize, size, background, PDF pages
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>   // for size_t
#include <optional>  // for optional
#include <string>    // for string
#include <vector>    // for vector

#include "model/DocumentListener.h"  // for DocumentListener
#include "model/PageRef.h"           // for PageRef
#include "model/PageTransform.h"     // for PageSize, PageChange
#include "util/Color.h"              // for Color

#include "filesystem.h"  // for path

class Document;
class DocumentHandler;
class EditRecorder;
class PageNavigation;
class UndoRedoHandler;
struct PageBackground;

/**
 * Page numbers are 0-based. The commands take the pages they work on; selectedPages() says which ones the user means.
 *
 * It hears about every change of the pages, also those of undo and redo, and keeps the page actions up to date.
 */
class PageController final: private DocumentListener {
public:
    /// `events` tells the listeners of the document about the changes
    PageController(Document& doc, UndoRedoHandler& undoRedo, DocumentHandler& events, PageNavigation& view);

    /// nullptr if there is none
    PageRef currentPage() const;
    /// The pages the user means: those chosen in the list of pages, or else the current one. Sorted.
    std::vector<size_t> selectedPages() const;

    enum class Selection { STAYS, ENDS };
    /// Every command of the user begins here. The selection ends if its elements change below it, or if the user is
    /// taken to another page: Delete would remove what is out of sight
    void startCommand(Selection selection);

    /// Disable / enable the actions which move between pages or change them
    void updatePageActions();
    /// Disables the paper color action on a page whose background has no color of its own
    void updateBackgroundSizeButton();

    /// Not a command by itself, as a page may come while the user draws: see startCommand()
    void insertPage(const PageRef& page, size_t position, bool shouldScrollToPage = true);
    /// Inserts a page which shows this page (0-based) of the document's PDF. Does nothing if there is none.
    void insertPageOfPdf(size_t pdfPage, size_t position);
    /// Inserts the given pages (0-based) of a PDF file at the given position. Returns an error message, empty upon
    /// success.
    std::string insertPdfPages(const fs::path& file, const std::vector<size_t>& pdfPages, size_t position);
    /// Appends the pages of the PDF after the last one which the document shows, as one undo step, and shows the first
    void appendNewPdfPages();

    void duplicatePages(const std::vector<size_t>& pages);

    /// Deletes these pages (as selectedPages() gives them), unless none would be left, and shows the place of the first
    void deletePages(const std::vector<size_t>& pages);
    /// Deletes these pages (in any order) as one undo step, and stays on the current page if that is not one of them.
    /// Deletes nothing and returns false if a page does not exist or none would be left.
    bool deletePagesStayingPut(std::vector<size_t> pages);

    /// Moves these pages (in any order) as a contiguous block to before insertBeforeIndex, as one undo step.
    void movePages(const std::vector<size_t>& pages, size_t insertBeforeIndex);
    /// Takes sorted pages, as selectedPages() gives them
    void movePagesTowardsBeginning(const std::vector<size_t>& pages);
    void movePagesTowardsEnd(const std::vector<size_t>& pages);

    /// Rotates whole pages: background, annotations and page format
    /// @param degreesCW 90, 180 or 270
    void rotatePages(const std::vector<size_t>& pages, int degreesCW);
    /// Turns and resizes pages, as one undo step. Tells the user if it does not work.
    void transformPages(const std::vector<size_t>& pages, const xoj::PageChange& change);

    // A page may have moved, or be gone, since the user was asked: those which are not in the document are left out

    /// The pages keep their paper color. With a picture or a PDF page, they get its size, too
    void setBackground(const std::vector<PageRef>& pages, const PageBackground& background);
    void setBackgroundColor(const PageRef& page, Color color);
    /// The content stays where it is, see transformPages() for the other ways
    void setPageSize(const std::vector<PageRef>& pages, xoj::PageSize size);

    /// The size which comes with a picture or a PDF page. nullopt for paper, or if there is no such PDF page
    std::optional<xoj::PageSize> sizeOf(const PageBackground& background) const;

    /// After undo or redo of a change of the list of pages
    /// @param page the one to show, if it is in the document. Otherwise the one which has its place
    void showAfterUndoRedo(const PageRef& page);

private:
    /// Announces the changes and adds the undo step. Returns whether anything has changed
    bool finishCommand(EditRecorder& edit, std::string text);

    // DocumentListener
    void pageListChanged() override;
    void pageSizeChanged(size_t page) override;
    void pageChanged(size_t page) override;

    std::vector<PageRef> pagesAt(const std::vector<size_t>& numbers) const;
    std::vector<PageRef> stillThere(const std::vector<PageRef>& pages) const;
    /// Scrolls there and makes it the current page
    void showPage(size_t page);

    Document& doc;
    UndoRedoHandler& undoRedo;
    DocumentHandler& events;
    PageNavigation& view;
};
