/*
 * Xournal++
 *
 * Search boxes and the page numbers of bookmarks follow the changes of the document
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include <cairo-pdf.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../PageViewTestPeer.h"
#include "control/Control.h"
#include "control/PageBackgroundChangeController.h"
#include "control/events/AppEvents.h"
#include "control/files/DocumentOpener.h"
#include "control/pages/PageController.h"
#include "gui/XournalView.h"
#include "model/Font.h"
#include "model/PageType.h"
#include "model/Text.h"
#include "undo/EditRecorder.h"
#include "undo/MoveUndoAction.h"
#include "undo/UndoRedoHandler.h"

#include "DocumentEdit.h"
#include "SidebarGtkFixture.h"

namespace {
using namespace xoj::sidebar_test;

class SearchBoxesGtk: public SidebarGtkFixture {
protected:
    void SetUp() override {
        SidebarGtkFixture::SetUp();
        if (IsSkipped() || HasFatalFailure()) {
            return;
        }
        auto t = std::make_unique<Text>();
        t->setFont(XojFont("Sans", 12));
        t->setText("needle");
        t->move(50, 60);
        text = t.get();
        edit([&](const DocumentWrite& write) { page()->getSelectedLayer()->addElement(write, std::move(t)); });
        size_t occurrences = 0;
        ASSERT_TRUE(control->searchTextOnPage("needle", 0, 1, &occurrences, nullptr));
        ASSERT_EQ(occurrences, 1U);
        before = boxes();
        ASSERT_EQ(before.size(), 1U);
    }

    PageRef page() const { return control->getDocument()->getPage(0); }

    std::vector<XojPdfRectangle> boxes() const {
        return PageViewTestPeer::searchBoxes(control->getWindow()->getXournal()->getViewFor(size_t{0}));
    }

    void expectBoxesAt(double dx, double dy, const char* when) {
        const auto now = boxes();
        ASSERT_EQ(now.size(), 1U) << when;
        EXPECT_NEAR(now[0].x1, before[0].x1 + dx, 0.01) << when;
        EXPECT_NEAR(now[0].y1, before[0].y1 + dy, 0.01) << when;
    }

    /// As the drag of a selection does
    void moveText(double dx, double dy) {
        edit([&] { text->move(dx, dy); });
        control->getUndoRedoHandler()->addUndoAction(
                std::make_unique<MoveUndoAction>(page(), std::vector<Element*>{text}, dx, dy));
        runMainLoop();
    }

    Text* text = nullptr;
    std::vector<XojPdfRectangle> before;
};

// T39/R7-5
TEST_F(SearchBoxesGtk, followAnEditOfTheText) {
    moveText(100, 200);
    expectBoxesAt(100, 200, "moved");
    control->getUndoRedoHandler()->undo();
    runMainLoop();
    expectBoxesAt(0, 0, "undone");
    control->getUndoRedoHandler()->redo();
    runMainLoop();
    expectBoxesAt(100, 200, "redone");
}

TEST_F(SearchBoxesGtk, goWithADeletedText) {
    EditRecorder recorder(*control->getDocument());
    const Element* gone[] = {text};
    recorder.remove(page(), *page()->getSelectedLayer(), gone);
    control->getUndoRedoHandler()->addUndoAction(recorder.finish("Delete"));
    runMainLoop();
    EXPECT_TRUE(boxes().empty());
    size_t occurrences = 7;
    EXPECT_FALSE(control->searchTextOnPage("needle", 0, 1, &occurrences, nullptr));
    EXPECT_EQ(occurrences, 0U);
}

TEST_F(SearchBoxesGtk, goWithAHiddenLayer) {
    layers()->setLayerVisible(1, false);
    runMainLoop();
    EXPECT_TRUE(boxes().empty()) << "hidden";
    layers()->setLayerVisible(1, true);
    runMainLoop();
    expectBoxesAt(0, 0, "shown again");
}

TEST_F(SearchBoxesGtk, stayGoneAfterTheSearchIsClosed) {
    control->searchTextOnPage("", 0, 0, nullptr, nullptr);
    moveText(10, 10);
    EXPECT_TRUE(boxes().empty());
}

class BookmarkNumbersGtk: public SidebarGtkFixture {
protected:
    void SetUp() override {
        SidebarGtkFixture::SetUp();
        if (IsSkipped() || HasFatalFailure()) {
            return;
        }
        pdfPath = fs::path(g_get_tmp_dir()) / "xoj-bookmark-numbers.pdf";
        cairo_surface_t* surface = cairo_pdf_surface_create(pdfPath.string().c_str(), 595, 842);
        cairo_t* cr = cairo_create(surface);
        cairo_show_page(cr);
        cairo_show_page(cr);
        cairo_pdf_surface_add_outline(surface, CAIRO_PDF_OUTLINE_ROOT, "Appendix", "page=2",
                                      cairo_pdf_outline_flags_t(0));
        cairo_destroy(cr);
        cairo_surface_destroy(surface);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(pdfPath, false, -1, [](bool) {});
        runMainLoop();
        ASSERT_EQ(control->getDocument()->getPageCount(), 2U);
        showTab(0);  // Contents
        ASSERT_TRUE(waitFor([this]() { return number() == "2"; }));
    }

    void TearDown() override {
        SidebarGtkFixture::TearDown();
        if (!pdfPath.empty()) {
            std::error_code ec;
            fs::remove(pdfPath, ec);
        }
    }

    /// The page number shown next to the bookmark "Appendix"
    std::string number() const {
        GtkWidget* title = findWidget(GTK_WIDGET(control->getGtkWindow()), [](GtkWidget* w) {
            return GTK_IS_LABEL(w) && g_strcmp0(gtk_label_get_text(GTK_LABEL(w)), "Appendix") == 0;
        });
        GtkWidget* label = title ? gtk_widget_get_next_sibling(title) : nullptr;
        return label ? gtk_label_get_text(GTK_LABEL(label)) : "(no row)";
    }

    fs::path pdfPath;
};

// T39
TEST_F(BookmarkNumbersGtk, followInsertedAndDeletedPages) {
    control->getPageBackgroundChangeController()->insertNewPage(0, false);
    runMainLoop();
    EXPECT_EQ(number(), "3") << "a page before it";
    control->getUndoRedoHandler()->undo();
    runMainLoop();
    EXPECT_EQ(number(), "2") << "undone";
}

TEST_F(BookmarkNumbersGtk, goWithThePdfBackground) {
    const PageRef page = control->getDocument()->getPage(1);
    page->setBackgroundType(xoj::test::writeTo(*page), PageType(PageTypeFormat::Plain));
    control->getEvents().noteEdited(page);
    runMainLoop();
    EXPECT_EQ(number(), "");
}

// Otherwise each stroke would wait until the page which is being drawn is finished
TEST_F(BookmarkNumbersGtk, anEditDoesNotWaitForADrawingThread) {
    Document* doc = control->getDocument();
    const PageRef page = doc->getPage(0);
    control->getEvents().noteEdited(page);
    runMainLoop();

    std::promise<void> locked;
    std::promise<void> told;
    std::atomic<bool> inTime = false;
    std::thread drawing([&] {
        doc->lock_shared();
        locked.set_value();
        inTime = told.get_future().wait_for(std::chrono::seconds(3)) == std::future_status::ready;
        doc->unlock_shared();
    });
    locked.get_future().wait();
    control->getEvents().noteEdited(page);
    runMainLoop();
    told.set_value();
    drawing.join();
    EXPECT_TRUE(inTime);
}

TEST_F(BookmarkNumbersGtk, followAMovedPage) {
    control->getPageController().movePages({1}, 0);
    runMainLoop();
    EXPECT_EQ(number(), "1");
}

}  // namespace
