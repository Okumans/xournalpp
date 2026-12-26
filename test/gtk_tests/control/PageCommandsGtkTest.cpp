/*
 * Xournal++
 *
 * Every page command as one row: the pages it leaves, the current page, what the page actions allow, and what undo and
 * redo make of it
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <string>
#include <vector>

#include <cairo-pdf.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../gui/SidebarGtkFixture.h"
#include "control/actions/ActionDatabase.h"
#include "control/pages/PageController.h"
#include "model/XojPage.h"
#include "undo/UndoRedoHandler.h"

#include "filesystem.h"

namespace {
using namespace xoj::sidebar_test;

struct Row {
    const char* name;
    size_t pageCount;
    size_t current;
    std::vector<size_t> picked;  ///< with Ctrl in the sidebar: the current page joins them. Empty: no selection
    void (*command)(Control&);
    const char* done;    ///< the state after the command
    const char* undone;  ///< nullptr if the command records no step
    const char* redone;
    /// The canvas picks the current page from what it shows, which depends on the size of the window: compare the pages
    bool anyCurrent = false;
};

void fire(Control& c, Action a) { c.getActionDatabase()->fireActivateAction(a); }
void before(Control& c) { fire(c, Action::NEW_PAGE_BEFORE); }
void after(Control& c) { fire(c, Action::NEW_PAGE_AFTER); }
void atEnd(Control& c) { fire(c, Action::NEW_PAGE_AT_END); }
void duplicate(Control& c) { fire(c, Action::DUPLICATE_PAGE); }
void remove(Control& c) { fire(c, Action::DELETE_PAGE); }
void earlier(Control& c) { fire(c, Action::MOVE_PAGE_TOWARDS_BEGINNING); }
void later(Control& c) { fire(c, Action::MOVE_PAGE_TOWARDS_END); }
void turnRight(Control& c) { fire(c, Action::ROTATE_PAGE_CW); }
void turnLeft(Control& c) { fire(c, Action::ROTATE_PAGE_CCW); }
void turnOver(Control& c) { fire(c, Action::ROTATE_PAGE_180); }
/// app.deletePages()
void deleteTheLastByNumber(Control& c) {
    c.getPageController().deletePagesStayingPut({c.getDocument()->getPageCount() - 1});
}
void deleteTheFirstByNumber(Control& c) { c.getPageController().deletePagesStayingPut({0}); }
/// Dragging in the sidebar
void dragTheFirstToTheEnd(Control& c) { c.getPageController().movePages({0}, c.getDocument()->getPageCount()); }

class PageCommandsGtk: public SidebarGtkFixture {
protected:
    /// Pages of the widths 100, 110, 120, ... and the height 200, so that each is known again
    void setUpPages(size_t count) {
        makePages(count);
        edit([&] {
            for (size_t i = 0; i < count; ++i) {
                control->getDocument()->getPage(i)->setSize(100 + 10 * static_cast<double>(i), 200);
            }
        });
        for (size_t i = 0; i < count; ++i) {
            control->firePageSizeChanged(i);
        }
        originals = pages();
        control->getUndoRedoHandler()->clearContents();
        runMainLoop();
    }

    void setUpCurrentAndSelection(const Row& row) {
        control->getScrollHandler()->jumpToPage(row.current);
        control->firePageSelected(row.current);
        runMainLoop();
        for (size_t page: row.picked) {
            pressKey(card(static_cast<int>(page)), GDK_KEY_space, GDK_CONTROL_MASK);
        }
        control->getPageController().updatePageActions();
    }

    /**
     * The pages by their size ("+" marks one which was not there at the start), then the current page and the actions
     * which are enabled: D delete, < > move, p n previous and next page, g go to page
     */
    std::string state() const {
        std::string res;
        for (const PageRef& page: pages()) {
            const bool original = std::find(originals.begin(), originals.end(), page) != originals.end();
            res += (original ? "" : "+") + std::to_string(static_cast<int>(page->getWidth()));
            if (page->getHeight() != 200) {
                res += "x" + std::to_string(static_cast<int>(page->getHeight()));
            }
            res += " ";
        }
        res += "@" + std::to_string(control->getCurrentPageNo()) + " ";
        const std::pair<char, Action> actions[] = {{'D', Action::DELETE_PAGE},
                                                   {'<', Action::MOVE_PAGE_TOWARDS_BEGINNING},
                                                   {'>', Action::MOVE_PAGE_TOWARDS_END},
                                                   {'p', Action::GOTO_PREVIOUS},
                                                   {'n', Action::GOTO_NEXT},
                                                   {'g', Action::GOTO_PAGE}};
        for (const auto& [letter, action]: actions) {
            res += control->getActionDatabase()->isActionEnabled(action) ? letter : '-';
        }
        return res;
    }

    void expectState(const Row& row, const char* expected, const char* when) const {
        auto cut = [&](const std::string& s) { return row.anyCurrent ? s.substr(0, s.find('@')) : s; };
        EXPECT_EQ(cut(state()), cut(expected)) << when;
    }

    void check(const Row& row) {
        SCOPED_TRACE(std::string(row.name) + ", " + std::to_string(row.pageCount) + " pages, current " +
                     std::to_string(row.current));
        setUpPages(row.pageCount);
        setUpCurrentAndSelection(row);
        auto* undo = control->getUndoRedoHandler();

        row.command(*control);
        runMainLoop();
        expectState(row, row.done, "done");
        if (!row.undone) {
            EXPECT_FALSE(undo->canUndo()) << undo->undoDescription();
            return;
        }
        ASSERT_TRUE(undo->canUndo());
        const std::string text = undo->undoDescription();
        undo->undo();
        runMainLoop();
        expectState(row, row.undone, "undone");
        EXPECT_FALSE(undo->canUndo()) << "one step";
        ASSERT_TRUE(undo->canRedo());
        undo->redo();
        runMainLoop();
        expectState(row, row.redone, "redone");
        EXPECT_EQ(undo->undoDescription(), text);
    }

    std::vector<PageRef> originals;
};

// As the program behaves now: undo and redo of a step which takes pages away do not always update the page actions.
// Some rows show Delete, "move later" or "next page" enabled in a document of one page.

TEST_F(PageCommandsGtk, insertingAPage) {
    for (const Row& row: std::vector<Row>{
                 {"before the only one",
                  1,
                  0,
                  {},
                  before,
                  "+841x595 100 @0 D->-ng",
                  "100 @0 D->-ng",
                  "+841x595 100 @0 D->-ng"},
                 {"before the first",
                  3,
                  0,
                  {},
                  before,
                  "+841x595 100 110 120 @0 D->-ng",
                  "100 110 120 @0 D->-ng",
                  "+841x595 100 110 120 @0 D->-ng"},
                 {"before the middle one",
                  3,
                  1,
                  {},
                  before,
                  "100 +841x595 110 120 @1 D<>png",
                  "100 110 120 @1 D<>png",
                  "100 +841x595 110 120 @1 D<>png"},
                 {"before the last",
                  3,
                  2,
                  {},
                  before,
                  "100 110 +841x595 120 @2 D<>png",
                  "100 110 120 @2 D<>png",
                  "100 110 +841x595 120 @2 D<>png"},
                 {"after the only one",
                  1,
                  0,
                  {},
                  after,
                  "100 +841x595 @1 D<-p-g",
                  "100 @0 D->-ng",
                  "100 +841x595 @1 D<-p-g"},
                 {"after the first",
                  3,
                  0,
                  {},
                  after,
                  "100 +841x595 110 120 @1 D<>png",
                  "100 110 120 @1 D<>png",
                  "100 +841x595 110 120 @1 D<>png"},
                 {"after the middle one",
                  3,
                  1,
                  {},
                  after,
                  "100 110 +841x595 120 @2 D<>png",
                  "100 110 120 @2 D<>png",
                  "100 110 +841x595 120 @2 D<>png"},
                 {"after the last",
                  3,
                  2,
                  {},
                  after,
                  "100 110 120 +841x595 @3 D<-p-g",
                  "100 110 120 @1 D<>png",
                  "100 110 120 +841x595 @3 D<-p-g"},
                 {"at the end",
                  3,
                  0,
                  {},
                  atEnd,
                  "100 110 120 +841x595 @3 D<-p-g",
                  "100 110 120 @1 D<>png",
                  "100 110 120 +841x595 @3 D<-p-g"},
                 {"after the current one, with pages selected",
                  3,
                  0,
                  {1, 2},
                  after,
                  "100 +841x595 110 120 @1 D<>png",
                  "100 110 120 @1 D<>png",
                  "100 +841x595 110 120 @1 D<>png"},
         }) {
        TearDown();
        SetUp();
        check(row);
    }
}

TEST_F(PageCommandsGtk, duplicatingPages) {
    for (const Row& row: std::vector<Row>{
                 {"the only one", 1, 0, {}, duplicate, "100 +100 @1 D<-p-g", "100 @0 D->-ng", "100 +100 @1 D<-p-g"},
                 {"the first",
                  3,
                  0,
                  {},
                  duplicate,
                  "100 +100 110 120 @1 D<>png",
                  "100 110 120 @1 D<>png",
                  "100 +100 110 120 @1 D<>png"},
                 {"the middle one",
                  3,
                  1,
                  {},
                  duplicate,
                  "100 110 +110 120 @2 D<>png",
                  "100 110 120 @2 D<>png",
                  "100 110 +110 120 @2 D<>png"},
                 {"the last",
                  3,
                  2,
                  {},
                  duplicate,
                  "100 110 120 +120 @3 D<-p-g",
                  "100 110 120 @2 D<>png",
                  "100 110 120 +120 @3 D<-p-g"},
                 {"two selected",
                  3,
                  0,
                  {2},
                  duplicate,
                  "100 110 120 +100 +120 @3 D<>png",
                  "100 110 120 @2 D<>png",
                  "100 110 120 +100 +120 @4 D<-p-g"},
                 {"all selected",
                  3,
                  0,
                  {1, 2},
                  duplicate,
                  "100 110 120 +100 +110 +120 @3 D<>png",
                  "100 110 120 @2 D<>png",
                  "100 110 120 +100 +110 +120 @5 D<-p-g"},
         }) {
        TearDown();
        SetUp();
        check(row);
    }
}

TEST_F(PageCommandsGtk, deletingPages) {
    for (const Row& row: std::vector<Row>{
                 {"the only one", 1, 0, {}, remove, "100 @0 ------", nullptr, nullptr},
                 {"the first", 3, 0, {}, remove, "110 120 @0 D->-ng", "100 110 120 @0 D->-ng", "110 120 @0 D->-ng"},
                 {"the middle one",
                  3,
                  1,
                  {},
                  remove,
                  "100 120 @1 D<-p-g",
                  "100 110 120 @1 D<>png",
                  "100 120 @1 D<>png"},
                 {"the last", 3, 2, {}, remove, "100 110 @1 D<-p-g", "100 110 120 @2 D<-p-g", "100 110 @1 D<>png"},
                 {"two selected", 3, 0, {2}, remove, "110 @0 ------", "100 110 120 @2 D<-p-g", "110 @0 D->-ng"},
                 {"the last two selected",
                  3,
                  1,
                  {2},
                  remove,
                  "100 @0 ------",
                  "100 110 120 @2 D<-p-g",
                  "100 @0 D->-ng"},
                 {"all selected", 3, 0, {1, 2}, remove, "100 110 120 @0 ----ng", nullptr, nullptr},
                 {"by number, not the current one",
                  3,
                  0,
                  {},
                  deleteTheLastByNumber,
                  "100 110 @0 D->-ng",
                  "100 110 120 @2 D<-p-g",
                  "100 110 @1 D<>png"},
                 {"by number, the current one",
                  3,
                  0,
                  {},
                  deleteTheFirstByNumber,
                  "110 120 @0 D->-ng",
                  "100 110 120 @0 D->-ng",
                  "110 120 @0 D->-ng"},
                 {"by number, before the current one",
                  3,
                  2,
                  {1, 2},
                  deleteTheFirstByNumber,
                  "110 120 @0 D->-ng",
                  "100 110 120 @0 D->-ng",
                  "110 120 @0 D->-ng"},
                 {"by number, the only one", 1, 0, {}, deleteTheFirstByNumber, "100 @0 ------", nullptr, nullptr},
         }) {
        TearDown();
        SetUp();
        check(row);
    }
}

TEST_F(PageCommandsGtk, movingPages) {
    for (const Row& row: std::vector<Row>{
                 {"the only one earlier", 1, 0, {}, earlier, "100 @0 ------", nullptr, nullptr},
                 {"the only one later", 1, 0, {}, later, "100 @0 ------", nullptr, nullptr},
                 {"the first earlier", 3, 0, {}, earlier, "100 110 120 @0 D->-ng", nullptr, nullptr},
                 {"the first later",
                  3,
                  0,
                  {},
                  later,
                  "110 100 120 @1 D<>png",
                  "100 110 120 @0 D->-ng",
                  "110 100 120 @1 D<>png"},
                 {"the middle one earlier",
                  3,
                  1,
                  {},
                  earlier,
                  "110 100 120 @0 D->-ng",
                  "100 110 120 @1 D<>png",
                  "110 100 120 @0 D->-ng"},
                 {"the middle one later",
                  3,
                  1,
                  {},
                  later,
                  "100 120 110 @2 D<-p-g",
                  "100 110 120 @1 D<>png",
                  "100 120 110 @2 D<-p-g"},
                 {"the last earlier",
                  3,
                  2,
                  {},
                  earlier,
                  "100 120 110 @1 D<>png",
                  "100 110 120 @2 D<-p-g",
                  "100 120 110 @1 D<>png"},
                 {"the last later", 3, 2, {}, later, "100 110 120 @2 D<-p-g", nullptr, nullptr},
                 {"two selected earlier",
                  3,
                  1,
                  {2},
                  earlier,
                  "110 120 100 @0 D->-ng",
                  "100 110 120 @1 D<-png",
                  "110 120 100 @0 D->-ng"},
                 {"two selected later",
                  3,
                  0,
                  {1},
                  later,
                  "120 100 110 @1 D<-png",
                  "100 110 120 @0 D->-ng",
                  "120 100 110 @1 D<-png"},
                 {"two apart later",
                  4,
                  0,
                  {2},
                  later,
                  "110 130 100 120 @2 D<-png",
                  "100 110 120 130 @0 D->-ng",
                  "110 130 100 120 @2 D<-png"},
                 {"the first dragged to the end",
                  3,
                  0,
                  {},
                  dragTheFirstToTheEnd,
                  "110 120 100 @2 D<-p-g",
                  "100 110 120 @0 D->-ng",
                  "110 120 100 @2 D<-p-g"},
                 {"the only one dragged", 1, 0, {}, dragTheFirstToTheEnd, "100 @0 ------", nullptr, nullptr},
         }) {
        TearDown();
        SetUp();
        check(row);
    }
}

TEST_F(PageCommandsGtk, rotatingPages) {
    for (const Row& row: std::vector<Row>{
                 {"the only one", 1, 0, {}, turnRight, "200x100 @0 ------", "100 @0 ------", "200x100 @0 ------"},
                 {"the first",
                  3,
                  0,
                  {},
                  turnLeft,
                  "200x100 110 120 @0 D->-ng",
                  "100 110 120 @0 D->-ng",
                  "200x100 110 120 @0 D->-ng"},
                 {"the middle one",
                  3,
                  1,
                  {},
                  turnOver,
                  "100 110 120 @1 D<>png",
                  "100 110 120 @1 D<>png",
                  "100 110 120 @1 D<>png"},
                 {"the last",
                  3,
                  2,
                  {},
                  turnRight,
                  "100 110 200x120 @2 D<-p-g",
                  "100 110 120 @2 D<-p-g",
                  "100 110 200x120 @2 D<-p-g"},
                 {"two selected",
                  3,
                  0,
                  {2},
                  turnRight,
                  "200x100 110 200x120 @0 D---ng",
                  "100 110 120 @0 D---ng",
                  "200x100 110 200x120 @0 D---ng"},
                 {"all selected",
                  3,
                  0,
                  {1, 2},
                  turnLeft,
                  "200x100 200x110 200x120 @0 ----ng",
                  "100 110 120 @0 ----ng",
                  "200x100 200x110 200x120 @0 ----ng",
                  true},
         }) {
        TearDown();
        SetUp();
        check(row);
    }
}

/// A widget in any window but `except`
GtkWidget* findInDialogs(GtkWindow* except, const std::function<bool(GtkWidget*)>& matches) {
    GtkWidget* found = nullptr;
    GList* list = gtk_window_list_toplevels();
    for (GList* l = list; l && !found; l = l->next) {
        if (l->data != except && gtk_widget_get_visible(GTK_WIDGET(l->data))) {
            found = findWidget(GTK_WIDGET(l->data), matches);
        }
    }
    g_list_free(list);
    return found;
}

class PageOfThePdfGtk: public PageCommandsGtk {
protected:
    void SetUp() override {
        PageCommandsGtk::SetUp();
        if (IsSkipped() || HasFatalFailure()) {
            return;
        }
        pdf = fs::temp_directory_path() / "xopp-page-commands.pdf";
        cairo_surface_t* surface = cairo_pdf_surface_create(pdf.string().c_str(), 300, 200);
        cairo_t* cr = cairo_create(surface);
        for (int i = 0; i < 2; ++i) {
            cairo_show_page(cr);
        }
        cairo_destroy(cr);
        cairo_surface_destroy(surface);
    }

    void TearDown() override {
        PageCommandsGtk::TearDown();
        std::error_code ec;
        fs::remove(pdf, ec);
    }

    /// Follows a link to a PDF page which the document does not show, and answers the question
    void answer(const char* response, size_t current, const char* done) {
        SCOPED_TRACE(response);
        setUpPages(3);
        ASSERT_TRUE(control->getDocument()->readPdf(pdf, false, false));
        setUpCurrentAndSelection({"", 3, current, {}, nullptr, "", nullptr, nullptr});
        control->askInsertPdfPage(1);
        runMainLoop();
        GtkWidget* dialog =
                findInDialogs(control->getGtkWindow(), [](GtkWidget* w) { return ADW_IS_MESSAGE_DIALOG(w); });
        ASSERT_NE(dialog, nullptr);
        adw_message_dialog_response(ADW_MESSAGE_DIALOG(dialog), response);
        runMainLoop();
        EXPECT_EQ(state(), done);
    }

    fs::path pdf;
};

// The dialog is answered with 2 (after the current page), 3 (at the end) or 1 (cancel)
TEST_F(PageOfThePdfGtk, insertingAMissingPage) { answer("2", 0, "100 +300 110 120 @1 D<>png"); }
TEST_F(PageOfThePdfGtk, appendingAMissingPage) { answer("3", 0, "100 110 120 +300 @3 D<-p-g"); }

}  // namespace
