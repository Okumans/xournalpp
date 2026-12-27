/*
 * Xournal++
 *
 * A search finds the words where they are now, also after the page was turned, resized or got another background
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <mutex>
#include <string>
#include <system_error>

#include <cairo-pdf.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/files/DocumentOpener.h"
#include "control/pages/PageController.h"
#include "model/DocumentWrite.h"
#include "model/PageTransform.h"
#include "undo/UndoRedoHandler.h"

#include "SidebarGtkFixture.h"

namespace {
using namespace xoj::sidebar_test;

class SearchAfterPageChangeGtk: public SidebarGtkFixture {
protected:
    void SetUp() override {
        SidebarGtkFixture::SetUp();
        if (IsSkipped() || HasFatalFailure()) {
            return;
        }
        // Two pages with the word at different places
        pdfPath = fs::path(g_get_tmp_dir()) / "xoj-search-after-change.pdf";
        cairo_surface_t* surface = cairo_pdf_surface_create(pdfPath.string().c_str(), 595, 842);
        cairo_t* cr = cairo_create(surface);
        cairo_set_font_size(cr, 24);
        cairo_move_to(cr, 60, 100);
        cairo_show_text(cr, "needle");
        cairo_show_page(cr);
        cairo_move_to(cr, 300, 600);
        cairo_show_text(cr, "needle");
        cairo_destroy(cr);
        cairo_surface_destroy(surface);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(pdfPath, false, -1, [](bool) {});
        runMainLoop();
        ASSERT_EQ(control->getDocument()->getPageCount(), 2U);
    }

    void TearDown() override {
        SidebarGtkFixture::TearDown();  // closes the document before its file goes
        if (!pdfPath.empty()) {
            std::error_code ec;
            fs::remove(pdfPath, ec);
        }
    }

    /// Where the search finds the word on the first page
    XojPdfRectangle find() {
        size_t occurrences = 0;
        XojPdfRectangle rect;
        EXPECT_TRUE(control->searchTextOnPage("needle", 0, 1, &occurrences, &rect));
        EXPECT_EQ(occurrences, 1U);
        return {std::min(rect.x1, rect.x2), std::min(rect.y1, rect.y2), std::max(rect.x1, rect.x2),
                std::max(rect.y1, rect.y2)};
    }

    static void expectAt(const XojPdfRectangle& found, double x1, double y1, double x2, double y2, const char* when) {
        EXPECT_NEAR(found.x1, x1, 1.5) << when;
        EXPECT_NEAR(found.y1, y1, 1.5) << when;
        EXPECT_NEAR(found.x2, x2, 1.5) << when;
        EXPECT_NEAR(found.y2, y2, 1.5) << when;
    }

    void transform(const xoj::PageChange& change) {
        control->getPageController().transformPages({0}, change);
        runMainLoop();
    }

    fs::path pdfPath;
};

// R7-5
TEST_F(SearchAfterPageChangeGtk, followsATurnedPageAndItsUndo) {
    const XojPdfRectangle r = find();
    control->getPageController().rotatePages({0}, 90);
    runMainLoop();
    // A quarter turn clockwise: (x, y) goes to (842 - y, x)
    expectAt(find(), 842 - r.y2, r.x1, 842 - r.y1, r.x2, "turned");
    control->getUndoRedoHandler()->undo();
    runMainLoop();
    expectAt(find(), r.x1, r.y1, r.x2, r.y2, "turned back");

    control->getPageController().rotatePages({0}, 180);  // the size of the page stays
    runMainLoop();
    expectAt(find(), 595 - r.x2, 842 - r.y2, 595 - r.x1, 842 - r.y1, "upside down");
}

TEST_F(SearchAfterPageChangeGtk, followsAResizedPage) {
    const XojPdfRectangle r = find();
    xoj::PageChange change;
    change.size = xoj::PageSize(1190, 1684);
    change.fit = xoj::PageChange::Fit::SCALE;
    transform(change);
    expectAt(find(), 2 * r.x1, 2 * r.y1, 2 * r.x2, 2 * r.y2, "twice the size");
}

TEST_F(SearchAfterPageChangeGtk, followsAnotherPdfPageAsBackground) {
    const XojPdfRectangle first = find();
    const PageRef page = control->getDocument()->getPage(0);
    for (const bool announced: {true, false}) {  // a plugin changes the background page without saying so
        SCOPED_TRACE(announced);
        edit([&](const DocumentWrite& write) { page->setBackgroundPdfPageNr(write, 1); });
        if (announced) {
            control->firePageChanged(0);
            runMainLoop();
        }
        const XojPdfRectangle second = find();
        EXPECT_GT(second.x1, first.x1 + 100) << "the word of the second PDF page";
        edit([&](const DocumentWrite& write) { page->setBackgroundPdfPageNr(write, 0); });
        if (announced) {
            control->firePageChanged(0);
            runMainLoop();
        }
        expectAt(find(), first.x1, first.y1, first.x2, first.y2, "the first again");
    }
}

}  // namespace
