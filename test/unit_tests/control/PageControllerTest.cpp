/*
 * Xournal++
 *
 * The page commands without a window
 *
 * @license GNU GPLv2 or later
 */

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

#include <cairo-pdf.h>
#include <gtest/gtest.h>

#include "control/pages/PageController.h"
#include "control/pages/PageNavigation.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/PageBackground.h"
#include "model/XojPage.h"
#include "undo/UndoRedoHandler.h"

#include "DocumentEdit.h"

namespace {

/// Remembers what the commands tell the window
class FakeNavigation final: public PageNavigation {
public:
    size_t currentPage() const override { return current; }
    std::vector<size_t> selectedPages() const override { return selected; }
    void finishInput() override { ++inputFinished; }
    void endSelection() override { ++selectionEnded; }
    void scrollToPage(size_t page) override { scrolledTo.push_back(page); }
    void selectPage(size_t page) override {
        current = page;
        selected.clear();
        commands->updatePageActions();
    }
    void updatePageNumbers() override {}
    void updateCursor() override {}
    void showPageType(const PageType& type) override { shownTypes.push_back(type.format); }
    void setActionEnabled(Action action, bool enabled) override { actions[action] = enabled; }
    void showError(const std::string& message) override { errors.push_back(message); }

    PageController* commands = nullptr;
    size_t current = 0;
    std::vector<size_t> selected;
    std::vector<size_t> scrolledTo;
    std::map<Action, bool> actions;
    std::vector<std::string> errors;
    int inputFinished = 0;
    int selectionEnded = 0;
    std::vector<PageTypeFormat> shownTypes;
};

class PageControllerTest: public testing::Test {
protected:
    PageControllerTest() {
        view.commands = &pages;
        for (int width: {100, 110, 120}) {
            doc.addPage(xoj::test::writeTo(doc), std::make_shared<XojPage>(width, 200));
        }
    }

    std::vector<int> widths() const {
        std::vector<int> res;
        for (size_t i = 0; i < doc.getPageCount(); ++i) {
            res.push_back(static_cast<int>(doc.getPage(i)->getWidth()));
        }
        return res;
    }

    DocumentHandler events;
    Document doc{&events};
    UndoRedoHandler undoRedo{doc, nullptr};
    FakeNavigation view;
    PageController pages{doc, undoRedo, events, view};
};

TEST_F(PageControllerTest, theSelectedPagesAreSortedAndExistOrElseTheCurrentOne) {
    view.current = 1;
    EXPECT_EQ(pages.selectedPages(), (std::vector<size_t>{1}));
    view.selected = {2, 0, 2, 7};
    EXPECT_EQ(pages.selectedPages(), (std::vector<size_t>{0, 2}));
    view.current = 7;
    view.selected = {};
    EXPECT_TRUE(pages.selectedPages().empty());
}

TEST_F(PageControllerTest, deletingFinishesTheInputAndShowsThePlaceOfTheFirstPage) {
    pages.deletePages({1, 2});
    EXPECT_EQ(widths(), (std::vector<int>{100}));
    EXPECT_EQ(view.inputFinished, 1);
    EXPECT_EQ(view.selectionEnded, 0) << "it is on another page, or goes with its page";
    EXPECT_EQ(view.scrolledTo, (std::vector<size_t>{0}));
    EXPECT_FALSE(view.actions.at(Action::DELETE_PAGE));
    EXPECT_NE(undoRedo.undoDescription().find("Page deleted"), std::string::npos);

    pages.deletePages({0});
    EXPECT_EQ(widths(), (std::vector<int>{100})) << "the only page stays";
}

TEST_F(PageControllerTest, deletingByNumberStaysOnTheCurrentPage) {
    view.current = 2;
    EXPECT_FALSE(pages.deletePagesStayingPut({0, 3})) << "a page which does not exist";
    EXPECT_FALSE(pages.deletePagesStayingPut({0, 1, 2})) << "no page would be left";
    EXPECT_EQ(view.inputFinished, 0);
    EXPECT_TRUE(pages.deletePagesStayingPut({0}));
    EXPECT_EQ(widths(), (std::vector<int>{110, 120}));
    EXPECT_EQ(view.scrolledTo, (std::vector<size_t>{1}));
}

TEST_F(PageControllerTest, duplicatingGoesToTheFirstCopy) {
    pages.duplicatePages({0, 2});
    EXPECT_EQ(widths(), (std::vector<int>{100, 110, 120, 100, 120}));
    EXPECT_EQ(view.current, 3U);
}

TEST_F(PageControllerTest, movingTakesTheCurrentPageAlong) {
    view.current = 0;
    pages.movePagesTowardsEnd({0});
    EXPECT_EQ(widths(), (std::vector<int>{110, 100, 120}));
    EXPECT_EQ(view.current, 1U);
    EXPECT_TRUE(view.actions.at(Action::MOVE_PAGE_TOWARDS_BEGINNING));
    pages.movePagesTowardsBeginning({1});
    EXPECT_EQ(widths(), (std::vector<int>{100, 110, 120}));
}

TEST_F(PageControllerTest, appendingPdfPagesWithoutAPdfSaysSo) {
    pages.appendNewPdfPages();
    EXPECT_EQ(view.errors.size(), 1U);
    EXPECT_EQ(doc.getPageCount(), 3U);
}

// The user is taken to the new page: Delete would remove a selection which is out of sight
TEST_F(PageControllerTest, pagesOfThePdfEndTheSelectionAndAreOneStep) {
    const auto pdf = std::filesystem::temp_directory_path() / "xopp-page-controller.pdf";
    cairo_surface_t* surface = cairo_pdf_surface_create(pdf.string().c_str(), 300, 200);
    cairo_t* cr = cairo_create(surface);
    for (int i = 0; i < 3; ++i) {
        cairo_show_page(cr);
    }
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    ASSERT_TRUE(doc.readPdf(pdf, false, false));
    std::error_code ignored;  // Windows keeps a file which is open
    std::filesystem::remove(pdf, ignored);
    ASSERT_EQ(doc.getPdfPageCount(), 3U);
    ASSERT_EQ(widths(), (std::vector<int>{100, 110, 120}));

    pages.insertPageOfPdf(0, 1);
    EXPECT_EQ(widths(), (std::vector<int>{100, 300, 110, 120}));
    EXPECT_EQ(view.selectionEnded, 1);
    EXPECT_EQ(view.current, 1U);

    undoRedo.clearContents();
    pages.appendNewPdfPages();
    EXPECT_EQ(widths(), (std::vector<int>{100, 300, 110, 120, 300, 300}));
    EXPECT_EQ(doc.getPage(4)->getPdfPageNr(), 1U);
    EXPECT_EQ(doc.getPage(5)->getPdfPageNr(), 2U);
    EXPECT_EQ(view.selectionEnded, 2);
    EXPECT_EQ(view.current, 4U);
    undoRedo.undo();
    EXPECT_EQ(widths(), (std::vector<int>{100, 300, 110, 120}));
    EXPECT_FALSE(undoRedo.canUndo());
    EXPECT_TRUE(view.errors.empty());
}

// Undo and redo announce the change of the list of pages, and nobody else has to think of the actions
TEST_F(PageControllerTest, thePageActionsFollowTheNumberOfPages) {
    doc.deletePage(xoj::test::writeTo(doc), 2);
    doc.deletePage(xoj::test::writeTo(doc), 1);
    auto enabled = [&] { return view.actions.at(Action::DELETE_PAGE) && view.actions.at(Action::GOTO_NEXT); };
    pages.insertPage(std::make_shared<XojPage>(130, 200), 1, false);
    EXPECT_TRUE(enabled());
    events.firePageSelected(0);
    {
        doc.deletePage(xoj::test::writeTo(doc), 1);
        events.firePageDeleted(1);
    }
    EXPECT_FALSE(view.actions.at(Action::DELETE_PAGE));
    EXPECT_FALSE(view.actions.at(Action::MOVE_PAGE_TOWARDS_END));
    EXPECT_FALSE(view.actions.at(Action::GOTO_NEXT));
}

TEST_F(PageControllerTest, aBackgroundKeepsThePaperColorAndLeavesOutPagesWhichAreGone) {
    const PageRef gone = std::make_shared<XojPage>(1, 1);
    const PageRef page = doc.getPage(1);
    pages.setBackgroundColor(page, Color(0xff000003U));
    pages.setBackground({page, gone}, {PageType(PageTypeFormat::Graph)});
    EXPECT_EQ(page->getBackgroundType().format, PageTypeFormat::Graph);
    EXPECT_EQ(page->getBackgroundColor(), Color(0xff000003U));
    EXPECT_NE(gone->getBackgroundType().format, PageTypeFormat::Graph);
    EXPECT_NE(undoRedo.undoDescription().find("Page background changed"), std::string::npos);
}

TEST_F(PageControllerTest, aPdfPageWhichDoesNotExistChangesNothing) {
    pages.setBackground({doc.getPage(0)}, PageBackground::ofPdfPage(3));
    EXPECT_FALSE(doc.getPage(0)->getBackgroundType().isPdfPage());
    EXPECT_FALSE(undoRedo.canUndo());
}

TEST_F(PageControllerTest, theSameSizeForAllPagesIsNoStep) {
    pages.setPageSize({doc.getPage(0)}, {100, 200});
    EXPECT_FALSE(undoRedo.canUndo());
    pages.setPageSize({doc.getPage(0), doc.getPage(1)}, {100, 200});
    EXPECT_EQ(widths(), (std::vector<int>{100, 100, 120}));
    EXPECT_NE(undoRedo.undoDescription().find("Page size changed"), std::string::npos);
}

}  // namespace
