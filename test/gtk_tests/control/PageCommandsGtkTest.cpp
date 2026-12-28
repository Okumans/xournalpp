/*
 * Xournal++
 *
 * Every page command as one row: the pages it leaves, the current page, what the page actions allow, and what undo and
 * redo make of it
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <functional>
#include <shared_mutex>
#include <string>
#include <vector>

#include <cairo-pdf.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../Onlooker.h"
#include "../gui/SidebarGtkFixture.h"
#include "../plugin/LuaApiFixture.h"
#include "control/actions/ActionDatabase.h"
#include "control/pages/PageController.h"
#include "control/pagetype/PageTypeHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "model/DocumentWrite.h"
#include "model/PageTransform.h"
#include "model/PaperSize.h"
#include "model/XojPage.h"
#include "undo/UndoRedoHandler.h"
#include "util/OutputStream.h"
#include "util/raii/GObjectSPtr.h"

#include "AnswerQuestion.h"
#include "config.h"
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

class PageCommandsGtk: public SidebarGtkFixture {
protected:
    /// The document as it would be saved, without what a save adds by itself
    std::string savedXml() const {
        struct StringOutput: OutputStream {
            std::string data;
            void write(const char* d, size_t n) override { data.append(d, n); }
            void close() override {}
        } out;
        {
            std::shared_lock lock(*control->getDocument());
            SaveHandler handler;
            handler.prepareSave(control->getDocument(), fs::path(g_get_tmp_dir()) / "xopp-page-commands.xopp");
            handler.saveTo(&out);
        }
        for (const std::string tag: {"preview", "title"}) {
            const std::string open = "<" + tag + ">", close = "</" + tag + ">";
            if (const size_t i = out.data.find(open); i != std::string::npos) {
                out.data.erase(i, out.data.find(close, i) - i + close.size());
            }
        }
        return out.data;
    }

    /// Pages of the widths 100, 110, 120, ... and the height 200, so that each is known again
    void setUpPages(size_t count) {
        makePages(count);
        edit([&](const DocumentWrite& write) {
            for (size_t i = 0; i < count; ++i) {
                control->getDocument()->getPage(i)->setSize(write, 100 + 10 * static_cast<double>(i), 200);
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

    /// Undoes or redoes a step. Whoever is told meanwhile sees the document as before the step or as after it: a save
    /// or a render between two parts of it would take what never was there
    void step(void (UndoRedoHandler::*direction)()) {
        const std::string before = savedXml();
        xoj::test::Onlooker onlooker(*control, [this] { return savedXml(); });
        (control->getUndoRedoHandler()->*direction)();
        const std::string after = savedXml();
        for (const std::string& seen: onlooker.seen) {
            EXPECT_TRUE(seen == before || seen == after) << (seen == "locked" ? seen : "half of the step was seen");
        }
    }

    void check(const Row& row) {
        SCOPED_TRACE(std::string(row.name) + ", " + std::to_string(row.pageCount) + " pages, current " +
                     std::to_string(row.current));
        setUpPages(row.pageCount);
        setUpCurrentAndSelection(row);
        auto* undo = control->getUndoRedoHandler();
        const std::string before = savedXml();

        row.command(*control);
        runMainLoop();
        expectState(row, row.done, "done");
        const std::string after = savedXml();
        if (!row.undone) {
            EXPECT_FALSE(undo->canUndo()) << undo->undoDescription();
            EXPECT_EQ(after, before);
            return;
        }
        ASSERT_TRUE(undo->canUndo());
        const std::string text = undo->undoDescription();
        step(&UndoRedoHandler::undo);
        runMainLoop();
        expectState(row, row.undone, "undone");
        EXPECT_EQ(savedXml(), before);
        EXPECT_FALSE(undo->canUndo()) << "one step";
        ASSERT_TRUE(undo->canRedo());
        step(&UndoRedoHandler::redo);
        runMainLoop();
        expectState(row, row.redone, "redone");
        EXPECT_EQ(savedXml(), after);
        EXPECT_EQ(undo->undoDescription(), text);
    }

    std::vector<PageRef> originals;
};

TEST_F(PageCommandsGtk, insertingAPage) {
    for (const Row& row: std::vector<Row>{
                 {"before the only one",
                  1,
                  0,
                  {},
                  before,
                  "+841x595 100 @0 D->-ng",
                  "100 @0 ------",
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
                  "100 110 120 @2 D<-p-g",
                  "100 110 +841x595 120 @2 D<>png"},
                 {"after the only one",
                  1,
                  0,
                  {},
                  after,
                  "100 +841x595 @1 D<-p-g",
                  "100 @0 ------",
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
                  "100 110 120 @2 D<-p-g",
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
                 {"the only one", 1, 0, {}, duplicate, "100 +100 @1 D<-p-g", "100 @0 ------", "100 +100 @1 D<-p-g"},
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
                  "100 110 120 @2 D<-p-g",
                  "100 110 +110 120 @2 D<>png"},
                 {"the last",
                  3,
                  2,
                  {},
                  duplicate,
                  "100 110 120 +120 @3 D<-p-g",
                  "100 110 120 @2 D<-p-g",
                  "100 110 120 +120 @3 D<-p-g"},
                 {"two selected",
                  3,
                  0,
                  {2},
                  duplicate,
                  "100 110 120 +100 +120 @3 D<>png",
                  "100 110 120 @2 D<-p-g",
                  "100 110 120 +100 +120 @4 D<-p-g"},
                 {"all selected",
                  3,
                  0,
                  {1, 2},
                  duplicate,
                  "100 110 120 +100 +110 +120 @3 D<>png",
                  "100 110 120 @2 D<-p-g",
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
                  "100 120 @1 D<-p-g"},
                 {"the last", 3, 2, {}, remove, "100 110 @1 D<-p-g", "100 110 120 @2 D<-p-g", "100 110 @1 D<-p-g"},
                 {"two selected", 3, 0, {2}, remove, "110 @0 ------", "100 110 120 @2 D<-p-g", "110 @0 ------"},
                 {"the last two selected",
                  3,
                  1,
                  {2},
                  remove,
                  "100 @0 ------",
                  "100 110 120 @2 D<-p-g",
                  "100 @0 ------"},
                 {"all selected", 3, 0, {1, 2}, remove, "100 110 120 @0 ----ng", nullptr, nullptr},
                 {"by number, not the current one",
                  3,
                  0,
                  {},
                  deleteTheLastByNumber,
                  "100 110 @0 D->-ng",
                  "100 110 120 @2 D<-p-g",
                  "100 110 @1 D<-p-g"},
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
        ASSERT_NO_FATAL_FAILURE(xoj::test::answerQuestion(GTK_WINDOW(dialog), response));
        runMainLoop();
        EXPECT_EQ(state(), done);
    }

    fs::path pdf;
};

// The dialog is answered with 2 (after the current page), 3 (at the end) or 1 (cancel)
TEST_F(PageOfThePdfGtk, insertingAMissingPage) { answer("2", 0, "100 +300 110 120 @1 D<>png"); }
TEST_F(PageOfThePdfGtk, appendingAMissingPage) { answer("3", 0, "100 110 120 +300 @3 D<-p-g"); }

/**
 * Commands which change the size or the background of pages, or insert pages with one. On three pages, the first one
 * being the current one:
 *    1  plain, 100 x 200
 *    2  shows a picture of 30 x 20 points, 110 x 200
 *    3  shows page 1 of a PDF of two pages, each 300 x 200
 * They change the size as well, as each background has its own.
 */
class PaperCommandsGtk: public PageOfThePdfGtk {
public:
    struct PaperRow {
        const char* name;
        std::function<void()> run;
        const char* outcome;  ///< paper(). If pages came or went, also the current page after undo and after redo:
                              ///< otherwise the canvas picks it from what the window has room for
        const char* steps;    ///< as in the Undo menu, the last one first
    };

    void setUpPaper() {
        setUpPages(3);
        auto* doc = control->getDocument();
        ASSERT_TRUE(doc->readPdf(pdf, false, false));
        BackgroundImage picture;
        {
            const auto png = fs::temp_directory_path() / "xopp-page-commands.png";
            cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 30, 20);
            cairo_surface_write_to_png(surface, png.string().c_str());
            cairo_surface_destroy(surface);
            picture.loadFile(png, nullptr);
            picture.setAttach(true);
            std::error_code ec;
            fs::remove(png, ec);
        }
        ASSERT_FALSE(picture.isEmpty());
        edit([&](const DocumentWrite& write) {
            doc->getPage(0)->setBackgroundType(write, PageType(PageTypeFormat::Plain));
            doc->getPage(1)->setBackgroundType(write, PageType(PageTypeFormat::Image));
            doc->getPage(1)->setBackgroundImage(write, picture);
            doc->getPage(2)->setBackgroundPdfPageNr(write, 0);
            doc->getPage(2)->setSize(write, 300, 200);
        });
        control->fireDocumentChanged(DOCUMENT_CHANGE_COMPLETE);
        control->getUndoRedoHandler()->clearContents();
        goTo(0);
    }

    void goTo(size_t page) {
        control->getScrollHandler()->scrollToPage(page);
        control->firePageSelected(page);
        runMainLoop();
    }

    /// The background and size of each page, then the current page and whether it has a paper color to change
    std::string paper() const {
        std::string res;
        for (const PageRef& page: pages()) {
            const PageType& type = page->getBackgroundType();
            res += PageTypeHandler::getStringForPageTypeFormat(type.format);
            if (type.isPdfPage()) {
                res += std::to_string(page->getPdfPageNr() + 1);
            }
            if (type.isImagePage()) {
                res += std::to_string(gdk_pixbuf_get_width(page->getBackgroundImage().getPixbuf()));
            }
            if (!type.config.empty()) {
                res += "(" + type.config + ")";
            }
            res += " " + std::to_string(static_cast<int>(page->getWidth())) + "x" +
                   std::to_string(static_cast<int>(page->getHeight()));
            if (const uint32_t color = uint32_t(page->getBackgroundColor()) & 0xffffffU; color != 0xffffffU) {
                res += " #" + std::to_string(color);
            }
            res += ", ";
        }
        return res + "@" + std::to_string(control->getCurrentPageNo()) +
               (control->getActionDatabase()->isActionEnabled(Action::PAPER_BACKGROUND_COLOR) ? " c" : " -");
    }

    PageBackgroundChangeController& papers() const { return *control->getPageBackgroundChangeController(); }
    PageController& commands() const { return control->getPageController(); }

    /// Accepts what the dialog for pictures or PDF pages proposes: the first picture, the first page not in use
    void acceptProposal() {
        runMainLoop();
        GtkWidget* ok = findInDialogs(control->getGtkWindow(), [](GtkWidget* w) {
            return GTK_IS_BUILDABLE(w) && g_strcmp0(gtk_buildable_get_buildable_id(GTK_BUILDABLE(w)), "btOk") == 0;
        });
        ASSERT_NE(ok, nullptr);
        g_signal_emit_by_name(ok, "clicked");
        runMainLoop();
    }

#ifdef ENABLE_PLUGINS
    void plugin(const std::string& body) {
        TestPlugin p(control.get(), "function run()\n" + body + "\nend");
        EXPECT_TRUE(p.call("run"));
    }
#endif

    std::vector<PaperRow> backgrounds();
    std::vector<PaperRow> sizesAndColors();
    std::vector<PaperRow> newPages();
    std::vector<PaperRow> fromPlugins();
    /// Runs every row. The pages are new ones for each: so the member function, not the rows
    void check(std::vector<PaperRow> (PaperCommandsGtk::*rows)());
};

auto PaperCommandsGtk::backgrounds() -> std::vector<PaperRow> {
    using Format = PageTypeFormat;
    const PageType graph(Format::Graph);
    return {
            {"graph paper", [=, this] { papers().changeBackground({control->getCurrentPage()}, graph); },
             "graph 100x200, :image30 110x200, :pdf1 300x200, @0 c", "Undo: Page background changed"},
            {"the same paper",
             [=, this] { papers().changeBackground({control->getCurrentPage()}, PageType(Format::Plain)); },
             "plain 100x200, :image30 110x200, :pdf1 300x200, @0 c", ""},
            {"graph paper on the page with the picture",
             [=, this] {
                 goTo(1);
                 papers().changeBackground({control->getCurrentPage()}, graph);
             },
             "plain 100x200, graph 110x200, :pdf1 300x200, @1 c", "Undo: Page background changed"},
            {"graph paper on the page of the PDF",
             [=, this] {
                 goTo(2);
                 papers().changeBackground({control->getCurrentPage()}, graph);
             },
             "plain 100x200, :image30 110x200, graph 300x200, @2 c", "Undo: Page background changed"},
            {"a picture",
             [=, this] {
                 papers().changeBackground({control->getCurrentPage()}, PageType(Format::Image));
                 acceptProposal();
             },
             ":image30 30x20, :image30 110x200, :pdf1 300x200, @1 -", "Undo: Page background changed"},
            {"a picture on the page of the PDF",
             [=, this] {
                 goTo(2);
                 papers().changeBackground({control->getCurrentPage()}, PageType(Format::Image));
                 acceptProposal();
             },
             "plain 100x200, :image30 110x200, :image30 30x20, @1 -", "Undo: Page background changed"},
            {"a PDF page",
             [=, this] {
                 papers().changeBackground({control->getCurrentPage()}, PageType(Format::Pdf));
                 acceptProposal();
             },
             ":pdf2 300x200, :image30 110x200, :pdf1 300x200, @0 -", "Undo: Page background changed"},
            {"a PDF page instead of the picture",
             [=, this] {
                 goTo(1);
                 papers().changeBackground({control->getCurrentPage()}, PageType(Format::Pdf));
                 acceptProposal();
             },
             "plain 100x200, :pdf2 300x200, :pdf1 300x200, @1 -", "Undo: Page background changed"},
            {"graph paper on all pages", [=, this] { papers().applyBackgroundToAllPages(graph); },
             "graph 100x200, graph 110x200, graph 300x200, @0 c", "Undo: Page background changed"},
            {"the paper of this page on all pages",
             [=, this] { papers().applyBackgroundToAllPages(control->getCurrentPage()->getBackgroundType()); },
             "plain 100x200, plain 110x200, plain 300x200, @0 c", "Undo: Page background changed"},
            {"the picture on all pages",
             [=, this] {
                 goTo(1);
                 papers().applyBackgroundToAllPages(control->getCurrentPage()->getBackgroundType());
                 acceptProposal();
             },
             ":image30 30x20, :image30 30x20, :image30 30x20, @0 -", "Undo: Page background changed"},
            {"a PDF page on all pages",
             [=, this] {
                 papers().applyBackgroundToAllPages(PageType(Format::Pdf));
                 acceptProposal();
             },
             ":pdf2 300x200, :pdf2 300x200, :pdf2 300x200, @0 -", "Undo: Page background changed"},
            {"without the missing PDF",
             [=, this] {
                 papers().applyBackgroundToAllPages(PageType(Format::Plain),
                                                    [](const XojPage& p) { return p.getBackgroundType().isPdfPage(); });
             },
             "plain 100x200, :image30 110x200, plain 300x200, @0 c", "Undo: Page background changed"},
            {"a paper for no page",
             [=, this] { papers().applyBackgroundToAllPages(graph, [](const XojPage&) { return false; }); },
             "plain 100x200, :image30 110x200, :pdf1 300x200, @0 c", ""},
    };
}

auto PaperCommandsGtk::sizesAndColors() -> std::vector<PaperRow> {
    const auto transformAll = [this](xoj::PageChange change) { commands().transformPages({0, 1, 2}, change); };
    return {
            {"size", [=, this] { papers().changePageSize({control->getCurrentPage()}, PaperSize(400, 500)); },
             "plain 400x500, :image30 110x200, :pdf1 300x200, @0 c", "Undo: Page size changed"},
            {"the same size", [=, this] { papers().changePageSize({control->getCurrentPage()}, PaperSize(100, 200)); },
             "plain 100x200, :image30 110x200, :pdf1 300x200, @0 c", ""},
            {"size of all pages", [=, this] { papers().applyPageSizeToAllPages(PaperSize(400, 500)); },
             "plain 400x500, :image30 400x500, :pdf1 400x500, @0 c", "Undo: Page size changed"},
            {"size of all pages, the first one has it",
             [=, this] { papers().applyPageSizeToAllPages(PaperSize(100, 200)); },
             "plain 100x200, :image30 100x200, :pdf1 100x200, @0 c", "Undo: Page size changed"},
            {"resize all, with the content",
             [=] {
                 xoj::PageChange c;
                 c.factor = 2;
                 c.fit = xoj::PageChange::Fit::SCALE;
                 transformAll(c);
             },
             "plain 200x400, :image30 220x400, :pdf1 600x400, @0 c", "Undo: Resize pages"},
            {"resize all to the size they have", [=] { transformAll({}); },
             "plain 100x200, :image30 110x200, :pdf1 300x200, @0 c", ""},
            {"color", [=, this] { commands().setBackgroundColor(pages()[0], Color(0xff000003U)); },
             "plain 100x200 #3, :image30 110x200, :pdf1 300x200, @0 c", "Undo: Page color changed"},
            {"the same color",
             [=, this] { commands().setBackgroundColor(pages()[0], pages()[0]->getBackgroundColor()); },
             "plain 100x200, :image30 110x200, :pdf1 300x200, @0 c", ""},
            {"color of a page which is gone",
             [=, this] { commands().setBackgroundColor(std::make_shared<XojPage>(1, 1), Color(0xff000003U)); },
             "plain 100x200, :image30 110x200, :pdf1 300x200, @0 c", ""},
    };
}

auto PaperCommandsGtk::newPages() -> std::vector<PaperRow> {
    using Format = PageTypeFormat;
    const PageType graph(Format::Graph);
    return {
            {"new page like this one",
             [=, this] {
                 commands().setBackgroundColor(pages()[0], Color(0xff000003U));
                 papers().insertNewPage(1);
             },
             "plain 100x200 #3, plain 841x595 #3, :image30 110x200, :pdf1 300x200, @1 c | 1 1",
             "Undo: Page inserted, Undo: Page color changed"},
            {"new page like the one with the picture",
             [=, this] {
                 goTo(1);
                 papers().setPaperSizeForNewPages(std::nullopt);
                 papers().setPageTypeForNewPages(std::nullopt);
                 papers().insertNewPage(2);
             },
             "plain 100x200, :image30 110x200, :image30 110x200, :pdf1 300x200, @2 - | 2 2", "Undo: Page inserted"},
            {"new page like the one of the PDF",
             [=, this] {
                 goTo(2);
                 papers().setPageTypeForNewPages(std::nullopt);
                 papers().insertNewPage(3);
             },
             "plain 100x200, :image30 110x200, :pdf1 300x200, :pdf1 300x200, @3 - | 2 3", "Undo: Page inserted"},
            {"new page with paper and size",
             [=, this] {
                 papers().setPageTypeForNewPages(graph);
                 papers().setPaperSizeForNewPages(PaperSize(400, 500));
                 papers().insertNewPage(1);
             },
             "plain 100x200, graph 400x500, :image30 110x200, :pdf1 300x200, @1 c | 1 1", "Undo: Page inserted"},
            {"new page with a picture",
             [=, this] {
                 papers().setPageTypeForNewPages(PageType(Format::Image));
                 papers().insertNewPage(1);
                 acceptProposal();
             },
             "plain 100x200, :image30 30x20, :image30 110x200, :pdf1 300x200, @1 - | 1 1", "Undo: Page inserted"},
            {"new page with a PDF page",
             [=, this] {
                 papers().setPageTypeForNewPages(PageType(Format::Pdf));
                 papers().insertNewPage(1);
                 acceptProposal();
             },
             "plain 100x200, :pdf2 300x200, :image30 110x200, :pdf1 300x200, @1 - | 1 1", "Undo: Page inserted"},
            {"new page while drawing",
             [=, this] {
                 papers().setPageTypeForNewPages(graph);
                 papers().insertNewPage(3, true);
             },
             "plain 100x200, :image30 110x200, :pdf1 300x200, graph 841x595, @0 c | 0 3", "Undo: Page inserted"},
            {"no picture while drawing",
             [=, this] {
                 papers().setPageTypeForNewPages(PageType(Format::Image));
                 papers().insertNewPage(3, true);
             },
             "plain 100x200, :image30 110x200, :pdf1 300x200, @0 c", ""},
            // PDF pages
            {"the PDF page which is missing", [=, this] { commands().insertPageOfPdf(1, 1); },
             "plain 100x200, :pdf2 300x200, :image30 110x200, :pdf1 300x200, @1 - | 1 1", "Undo: Page inserted"},
            {"a PDF page which does not exist", [=, this] { commands().insertPageOfPdf(7, 1); },
             "plain 100x200, :image30 110x200, :pdf1 300x200, @0 c", ""},
            {"new PDF pages at the end", [=, this] { commands().appendNewPdfPages(); },
             "plain 100x200, :image30 110x200, :pdf1 300x200, :pdf2 300x200, @3 - | 2 3", "Undo: Page inserted"},
#ifdef ENABLE_QPDF
            {"pages of a PDF file", [=, this] { EXPECT_EQ(commands().insertPdfPages(pdf, {1, 0}, 1), ""); },
             "plain 100x200, :pdf3 300x200, :pdf4 300x200, :image30 110x200, :pdf1 300x200, @1 - | 1 2",
             "Undo: Page inserted"},
#endif
    };
}

auto PaperCommandsGtk::fromPlugins() -> std::vector<PaperRow> {
    std::vector<PaperRow> all;
#ifdef ENABLE_PLUGINS
    const auto lua = [&](const char* body, const char* done, const char* steps, size_t current = 0) {
        all.push_back({body,
                       [=, this] {
                           goTo(current);
                           plugin(body);
                       },
                       done, steps});
    };
    lua("app.changeCurrentPageBackground('graph', 'm1=20')",
        "graph(m1=20) 100x200, :image30 110x200, :pdf1 300x200, @0 c", "Undo: Page background changed");
    lua("app.changeCurrentPageBackground('plain')", "plain 100x200, :image30 110x200, :pdf1 300x200, @0 c", "");
    lua("app.changeBackgroundPdfPageNr(2, false)", ":pdf2 300x200, :image30 110x200, :pdf1 300x200, @0 -",
        "Undo: Page background changed");
    lua("app.changeBackgroundPdfPageNr(2, false) --[[ instead of the picture ]]",
        "plain 100x200, :pdf2 300x200, :pdf1 300x200, @1 -", "Undo: Page background changed", 1);
    lua("app.changeBackgroundPdfPageNr(1, true)", "plain 100x200, :image30 110x200, :pdf2 300x200, @2 -",
        "Undo: Page background changed", 2);
    lua("app.changeBackgroundPdfPageNr(1, false)", "plain 100x200, :image30 110x200, :pdf1 300x200, @2 -", "", 2);
    lua("assert(not pcall(app.changeBackgroundPdfPageNr, 1, true))",
        "plain 100x200, :image30 110x200, :pdf1 300x200, @0 c", "");
    lua("assert(not pcall(app.changeBackgroundPdfPageNr, 3, false))",
        "plain 100x200, :image30 110x200, :pdf1 300x200, @0 c", "");
    lua("app.setPageSize(400, 500)", "plain 400x500, :image30 110x200, :pdf1 300x200, @0 c", "Undo: Page size changed");
    lua("app.setPageSize(10, 20, true)", "plain 110x220, :image30 110x200, :pdf1 300x200, @0 c",
        "Undo: Page size changed");
    lua("app.setPageSize(100, 200)", "plain 100x200, :image30 110x200, :pdf1 300x200, @0 c", "");
    lua("app.setPageSize(-1000, 0, true)", "plain 100x200, :image30 110x200, :pdf1 300x200, @0 c", "");
    lua("app.setBackgroundName('Paper')", "plain 100x200, :image30 110x200, :pdf1 300x200, @0 c",
        "Undo: Rename background");
    lua("app.deletePages({2, 3})", "plain 100x200, @0 c | 2 0", "Undo: Page deleted");
#endif
    return all;
}

/// Undo and redo bring back the document exactly
void PaperCommandsGtk::check(std::vector<PaperRow> (PaperCommandsGtk::*rows)()) {
    const size_t count = (this->*rows)().size();
    for (size_t i = 0; i < count; ++i) {
        if (i > 0) {
            TearDown();
            SetUp();
        }
        const PaperRow row = (this->*rows)()[i];
        SCOPED_TRACE(row.name);
        setUpPaper();
        auto* undo = control->getUndoRedoHandler();
        const std::string before = savedXml();

        row.run();
        runMainLoop();
        std::string outcome = paper();
        const std::string after = savedXml();
        std::string steps;
        while (undo->canUndo()) {
            steps += (steps.empty() ? "" : ", ") + undo->undoDescription();
            step(&UndoRedoHandler::undo);
            runMainLoop();
        }
        EXPECT_EQ(savedXml(), before);
        const size_t current = control->getCurrentPageNo();
        while (undo->canRedo()) {
            step(&UndoRedoHandler::redo);
            runMainLoop();
        }
        EXPECT_EQ(savedXml(), after);
        if (pages().size() != 3) {
            outcome += " | " + std::to_string(current) + " " + std::to_string(control->getCurrentPageNo());
        }
        EXPECT_EQ(outcome, row.outcome);
        EXPECT_EQ(steps, row.steps);
    }
}

TEST_F(PaperCommandsGtk, backgrounds) { check(&PaperCommandsGtk::backgrounds); }
TEST_F(PaperCommandsGtk, sizesAndColors) { check(&PaperCommandsGtk::sizesAndColors); }
TEST_F(PaperCommandsGtk, newPages) { check(&PaperCommandsGtk::newPages); }
TEST_F(PaperCommandsGtk, fromPlugins) { check(&PaperCommandsGtk::fromPlugins); }

}  // namespace
