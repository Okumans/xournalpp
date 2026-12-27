#include "PageBackgroundChangeController.h"

#include <algorithm>     // for min
#include <memory>        // for make_shared
#include <shared_mutex>  // for shared_lock
#include <utility>       // for move

#include "control/pages/PageController.h"           // for PageController
#include "control/pages/PageNavigation.h"           // for PageNavigation
#include "control/pages/PaperQuestions.h"           // for PaperQuestions
#include "control/settings/PageTemplateSettings.h"  // for PageTemplateSettings
#include "control/settings/Settings.h"              // for Settings
#include "model/Document.h"                         // for Document
#include "model/DocumentHandler.h"                  // for DocumentHandler
#include "model/PageBackground.h"                   // for PageBackground
#include "model/XojPage.h"                          // for XojPage
#include "util/Assert.h"                            // for xoj_assert
#include "util/i18n.h"                              // for _

PageBackgroundChangeController::PageBackgroundChangeController(PageController& pages, const Document& doc,
                                                               DocumentHandler& events, const Settings& settings,
                                                               PageNavigation& view, PaperQuestions& questions):
        pages(pages),
        doc(doc),
        view(view),
        questions(questions),
        settings(settings),
        pageTypeForNewPages(settings.getPageTemplateSettings().getPageInsertType()) {
    registerListener(&events);
}

auto PageBackgroundChangeController::currentPage() const -> PageRef { return pages.currentPage(); }

void PageBackgroundChangeController::withBackground(const PageType& type,
                                                    std::function<void(PageBackground)> callback) {
    if (type.isImagePage()) {
        questions.choosePicture(aliveFlag.bind([callback = std::move(callback)](BackgroundImage image) {
            callback(PageBackground::ofImage(std::move(image)));
        }));
    } else if (type.isPdfPage()) {
        if (doc.getPdfPageCount() == 0) {
            view.showError(_("You don't have any PDF pages to select from. Cancel operation.\n"
                             "Please select another background type: Menu \"Journal\" → \"Configure Page Template\"."));
            return;
        }
        questions.choosePdfPage(aliveFlag.bind(
                [callback = std::move(callback)](size_t pdfPage) { callback(PageBackground::ofPdfPage(pdfPage)); }));
    } else {
        callback(PageBackground{type});
    }
}

void PageBackgroundChangeController::changeBackground(std::vector<PageRef> changed, const PageType& pageType) {
    withBackground(pageType, [this, changed = std::move(changed)](const PageBackground& background) {
        pages.setBackground(changed, background);
    });
}

void PageBackgroundChangeController::applyBackgroundToAllPages(const PageType& pt,
                                                               const std::function<bool(const XojPage&)>& which) {
    withBackground(pt, [this, which](const PageBackground& background) {
        std::vector<PageRef> changed = allPages();
        if (which) {
            std::erase_if(changed, [&which](const PageRef& page) { return !which(*page); });
        }
        pages.setBackground(changed, background);
    });
}

void PageBackgroundChangeController::changePageSize(const std::vector<PageRef>& changed, const PaperSize& pageSize) {
    pages.setPageSize(changed, {pageSize.width, pageSize.height}, _("Page background changed"));
}

void PageBackgroundChangeController::applyPageSizeToAllPages(const PaperSize& paperSize) {
    changePageSize(allPages(), paperSize);
}

auto PageBackgroundChangeController::allPages() const -> std::vector<PageRef> {
    std::shared_lock lock(doc);
    std::vector<PageRef> all;
    all.reserve(doc.getPageCount());
    for (size_t i = 0; i < doc.getPageCount(); ++i) {
        all.push_back(doc.getPage(i));
    }
    return all;
}

void PageBackgroundChangeController::setPageTypeForNewPages(const std::optional<PageType>& pt) {
    this->pageTypeForNewPages = pt;
}
void PageBackgroundChangeController::setPaperSizeForNewPages(const std::optional<PaperSize>& ps) {
    this->paperSizeForNewPages = ps;
}

void PageBackgroundChangeController::insertNewPage(size_t position, bool automatedInsertion) {
    if (automatedInsertion && pageTypeForNewPages && pageTypeForNewPages->isSpecial()) {
        return;
    }
    const PageRef current = currentPage();
    xoj_assert(current);

    auto insert = [this, position, automatedInsertion](const PageBackground& background, xoj::PageSize size) {
        if (!automatedInsertion) {
            pages.startCommand(PageController::Selection::ENDS);
        }
        auto page = std::make_shared<XojPage>(size.width, size.height);
        page->setBackground(background);
        pages.insertPage(page, std::min(position, doc.getPageCount()), !automatedInsertion);
    };

    const xoj::PageSize currentSize{current->getWidth(), current->getHeight()};
    const xoj::PageSize paperSize = paperSizeForNewPages ?
                                            xoj::PageSize{paperSizeForNewPages->width, paperSizeForNewPages->height} :
                                            currentSize;
    if (!pageTypeForNewPages) {
        PageBackground background = current->getBackground();
        if (background.type.isSpecial()) {
            background.color = Colors::white;
            insert(background, currentSize);
        } else {
            insert(background, paperSize);
        }
        return;
    }

    withBackground(*pageTypeForNewPages, [this, insert, paperSize](PageBackground background) {
        if (!background.type.isSpecial()) {
            background.color = settings.getPageTemplateSettings().getBackgroundColor();
        }
        insert(background, pages.sizeOf(background).value_or(paperSize));
    });
}

void PageBackgroundChangeController::pageSizeChanged(size_t page) { pageChanged(page); }

void PageBackgroundChangeController::pageChanged(size_t page) {
    if (page == view.currentPage()) {
        showBackgroundOfPage(page);
    }
}

void PageBackgroundChangeController::pageSelected(size_t page) { showBackgroundOfPage(page); }

void PageBackgroundChangeController::showBackgroundOfPage(size_t pageNr) {
    std::shared_lock lock(doc);
    const PageRef page = doc.getPage(pageNr);
    lock.unlock();
    if (page) {
        view.showPageType(page->getBackgroundType());
    }
}
