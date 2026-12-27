/*
 * Xournal++
 *
 * The page commands without a window
 *
 * @license GNU GPLv2 or later
 */

#include <map>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "control/pages/PageController.h"
#include "control/pages/PageNavigation.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/XojPage.h"
#include "undo/UndoRedoHandler.h"

namespace {

/// Remembers what the commands tell the window
class FakeNavigation final: public PageNavigation {
public:
    size_t currentPage() const override { return current; }
    std::vector<size_t> selectedPages() const override { return selected; }
    void endEditing() override { ++editingEnded; }
    void scrollToPage(size_t page) override { scrolledTo.push_back(page); }
    void selectPage(size_t page) override { current = page; }
    void updatePageNumbers() override {}
    void updateCursor() override {}
    void setActionEnabled(Action action, bool enabled) override { actions[action] = enabled; }
    void showError(const std::string& message) override { errors.push_back(message); }

    size_t current = 0;
    std::vector<size_t> selected;
    std::vector<size_t> scrolledTo;
    std::map<Action, bool> actions;
    std::vector<std::string> errors;
    int editingEnded = 0;
};

class PageControllerTest: public testing::Test {
protected:
    PageControllerTest() {
        for (int width: {100, 110, 120}) {
            doc.addPage(std::make_shared<XojPage>(width, 200));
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
    UndoRedoHandler undoRedo{nullptr};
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

TEST_F(PageControllerTest, deletingEndsTheEditingAndShowsThePlaceOfTheFirstPage) {
    pages.deletePages({1, 2});
    EXPECT_EQ(widths(), (std::vector<int>{100}));
    EXPECT_EQ(view.editingEnded, 1);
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
    EXPECT_EQ(view.editingEnded, 0);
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

}  // namespace
