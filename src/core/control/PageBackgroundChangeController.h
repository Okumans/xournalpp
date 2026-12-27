/*
 * Xournal++
 *
 * Paper for pages: asks for what a background needs, and knows what new pages look like
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>     // for size_t
#include <functional>  // for function
#include <optional>    // for optional
#include <vector>      // for vector

#include "model/DocumentListener.h"  // for DocumentListener
#include "model/PageRef.h"           // for PageRef
#include "model/PageType.h"          // for PageType
#include "model/PaperSize.h"         // for PaperSize
#include "util/raii/AliveFlag.h"     // for AliveFlag

class Document;
class DocumentHandler;
class PageController;
class PageNavigation;
class PaperQuestions;
class Settings;
struct PageBackground;

/// The changes themselves are commands of PageController
class PageBackgroundChangeController final: private DocumentListener {
public:
    PageBackgroundChangeController(PageController& pages, const Document& doc, DocumentHandler& events,
                                   const Settings& settings, PageNavigation& view, PaperQuestions& questions);
    ~PageBackgroundChangeController() override = default;

    /// The page the user sees. nullptr if there is none
    PageRef currentPage() const;

    /// Gives this background to the pages, as one undo step. Asks the user which picture or PDF page it is.
    void changeBackground(std::vector<PageRef> pages, const PageType& pageType);
    void changePageSize(const std::vector<PageRef>& pages, const PaperSize& pageSize);
    /// Gives the background to all pages, or to those which `which` picks, as one undo step
    void applyBackgroundToAllPages(const PageType& pt, const std::function<bool(const XojPage&)>& which = {});
    void applyPageSizeToAllPages(const PaperSize& paperSize);

    /**
     * @brief (Un)set the page type for newly created pages
     * @param pageType The new page type.
     *      Passing std::nullopt will unset the page type.
     *      If the page type is not set, newly created pages will have the same type as the current page.
     */
    void setPageTypeForNewPages(const std::optional<PageType>& pageType);
    /**
     * @brief (Un)set the paper size for newly created pages
     * @param paperSize The new paper size.
     *      Passing std::nullopt will unset the paper size.
     *      If the page size is not set, newly created pages will have the same format as the current page.
     */
    void setPaperSizeForNewPages(const std::optional<PaperSize>& paperSize);
    /// @param automatedInsertion The page comes by itself: it disturbs nothing, and is never one the user is asked for
    void insertNewPage(size_t position, bool automatedInsertion = false);

private:
    // DocumentListener
    void pageSizeChanged(size_t page) override;
    void pageChanged(size_t page) override;
    void pageSelected(size_t page) override;

    /// Shows the background type of the page in the menu. Takes the number: in pageSelected(), the view may not
    /// consider that page the current one yet.
    void showBackgroundOfPage(size_t pageNr);

    /// `callback` gets the background of this type, once the user has chosen the picture or the PDF page
    void withBackground(const PageType& type, std::function<void(PageBackground)> callback);
    std::vector<PageRef> allPages() const;

    PageController& pages;
    const Document& doc;
    PageNavigation& view;
    PaperQuestions& questions;
    const Settings& settings;
    std::optional<PageType> pageTypeForNewPages;
    std::optional<PaperSize> paperSizeForNewPages;
    xoj::util::AliveFlag aliveFlag;
};
