/*
 * Xournal++
 *
 * The "Paper Background" menu: its state is the background of the current page, its entries ask for a change.
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

#include <cairo-pdf.h>
#include <cairo.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/PageBackgroundChangeController.h"
#include "control/files/DocumentOpener.h"
#include "control/pages/PageController.h"
#include "control/pagetype/PageTypeHandler.h"
#include "model/PageType.h"
#include "undo/UndoRedoHandler.h"

#include "SidebarGtkFixture.h"
#include "filesystem.h"

namespace {

using xoj::sidebar_test::runMainLoop;
using xoj::sidebar_test::waitFor;

constexpr auto MENU_ACTION = "menu.pick-page-type";
constexpr auto APPLY_ALL_ACTION = "menu.apply-current-page-type-to-all-pages";
constexpr auto NEW_PAGE_ACTION = "select-page-type-of-new-page";

class PageTypeMenuGtkTest: public xoj::sidebar_test::SidebarGtkFixture {
protected:
    void TearDown() override {
        for (GtkWindow* w: dialogs()) {
            gtk_window_close(w);
        }
        runMainLoop(100);
        SidebarGtkFixture::TearDown();
        std::error_code ec;
        fs::remove(pdf, ec);
    }

    /// Opens a PDF of two pages: both pages have it as background
    void openPdf() {
        pdf = fs::temp_directory_path() / "xopp_gtk_page_type_menu.pdf";
        cairo_surface_t* s = cairo_pdf_surface_create(pdf.string().c_str(), 200, 260);
        cairo_t* cr = cairo_create(s);
        for (int i = 0; i < 2; ++i) {
            cairo_rectangle(cr, 20, 20, 60, 60);
            cairo_fill(cr);
            cairo_show_page(cr);
        }
        cairo_destroy(cr);
        cairo_surface_destroy(s);

        const auto done = std::make_shared<bool>(false);  // for a late callback
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(pdf, false, -1,
                                                                             [done](bool) { *done = true; });
        ASSERT_TRUE(waitFor([done] { return *done; }));
        runMainLoop();  // and what the window does about the new document
        ASSERT_EQ(control->getDocument()->getPdfPageCount(), 2U);
    }

    uint64_t entryOf(PageTypeFormat format) const {
        const auto& plain = control->getPageTypes()->getPageTypes();
        const auto& special = control->getPageTypes()->getSpecialPageTypes();
        for (size_t i = 0; i < plain.size() + special.size(); ++i) {
            const auto& info = i < plain.size() ? plain[i] : special[i - plain.size()];
            if (info->page.format == format) {
                return i;
            }
        }
        ADD_FAILURE() << "no entry for the format " << static_cast<int>(format);
        return 0;
    }

    void activate(const char* action, GVariant* target) {
        g_action_group_activate_action(G_ACTION_GROUP(control->getGtkWindow()), action, target);
        runMainLoop();
    }
    void choose(PageTypeFormat format) { activate(MENU_ACTION, g_variant_new_uint64(entryOf(format))); }

    uint64_t stateOf(const char* action) const {
        GVariant* state = g_action_group_get_action_state(G_ACTION_GROUP(control->getGtkWindow()), action);
        const uint64_t value = g_variant_get_uint64(state);
        g_variant_unref(state);
        return value;
    }
    uint64_t menuState() const { return stateOf(MENU_ACTION); }

    PageTypeFormat currentFormat() const { return control->getCurrentPage()->getBackgroundType().format; }

    /// The visible windows besides the main one
    std::vector<GtkWindow*> dialogs() const {
        std::vector<GtkWindow*> res;
        GListModel* toplevels = gtk_window_get_toplevels();
        for (guint i = 0; i < g_list_model_get_n_items(toplevels); ++i) {
            auto* w = GTK_WINDOW(g_list_model_get_item(toplevels, i));
            if (w != control->getGtkWindow() && gtk_widget_get_mapped(GTK_WIDGET(w))) {
                res.push_back(w);
            }
            g_object_unref(w);
        }
        return res;
    }

    void closeDialog() {
        const auto open = dialogs();
        ASSERT_EQ(open.size(), 1U);
        gtk_window_close(open.front());
        runMainLoop();
        ASSERT_TRUE(dialogs().empty());
    }

    fs::path pdf;
};

TEST_F(PageTypeMenuGtkTest, aPageWithAPdfBackgroundCanPickAnotherPdfPage) {
    openPdf();
    ASSERT_EQ(currentFormat(), PageTypeFormat::Pdf);
    ASSERT_EQ(menuState(), entryOf(PageTypeFormat::Pdf));
    ASSERT_TRUE(dialogs().empty());

    choose(PageTypeFormat::Pdf);
    EXPECT_EQ(dialogs().size(), 1U) << "the PDF page picker";
}

TEST_F(PageTypeMenuGtkTest, aCancelledPdfPickerOpensAgain) {
    openPdf();
    choose(PageTypeFormat::Plain);
    ASSERT_EQ(currentFormat(), PageTypeFormat::Plain);

    choose(PageTypeFormat::Pdf);
    ASSERT_NO_FATAL_FAILURE(closeDialog());
    EXPECT_EQ(menuState(), entryOf(PageTypeFormat::Plain));

    choose(PageTypeFormat::Pdf);
    EXPECT_EQ(dialogs().size(), 1U) << "the PDF page picker";
}

TEST_F(PageTypeMenuGtkTest, aCancelledImagePickerOpensAgain) {
    const PageTypeFormat before = currentFormat();

    choose(PageTypeFormat::Image);
    ASSERT_NO_FATAL_FAILURE(closeDialog());
    EXPECT_EQ(menuState(), entryOf(before));

    choose(PageTypeFormat::Image);
    EXPECT_EQ(dialogs().size(), 1U) << "the image picker";
}

TEST_F(PageTypeMenuGtkTest, theMessageAboutMissingPdfPagesShowsAgain) {
    const PageTypeFormat before = currentFormat();

    choose(PageTypeFormat::Pdf);
    ASSERT_NO_FATAL_FAILURE(closeDialog());
    EXPECT_EQ(menuState(), entryOf(before));

    choose(PageTypeFormat::Pdf);
    EXPECT_EQ(dialogs().size(), 1U) << "the error message";
}

TEST_F(PageTypeMenuGtkTest, anUndoneBackgroundCanBeChosenAgain) {
    choose(PageTypeFormat::Plain);
    choose(PageTypeFormat::Ruled);
    ASSERT_EQ(currentFormat(), PageTypeFormat::Ruled);

    control->getUndoRedoHandler()->undo();
    runMainLoop();
    ASSERT_EQ(currentFormat(), PageTypeFormat::Plain);
    EXPECT_EQ(menuState(), entryOf(PageTypeFormat::Plain));

    control->getUndoRedoHandler()->redo();
    runMainLoop();
    EXPECT_EQ(menuState(), entryOf(PageTypeFormat::Ruled));

    control->getUndoRedoHandler()->undo();
    runMainLoop();
    choose(PageTypeFormat::Ruled);
    EXPECT_EQ(currentFormat(), PageTypeFormat::Ruled);
}

TEST_F(PageTypeMenuGtkTest, choosingThePlainTypeThePageHasRecordsNothing) {
    ASSERT_FALSE(control->getCurrentPage()->getBackgroundType().isSpecial());
    ASSERT_FALSE(control->getUndoRedoHandler()->canUndo());

    choose(currentFormat());
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
}

TEST_F(PageTypeMenuGtkTest, theMenuFollowsTheCurrentPage) {
    makePages(2);
    choose(PageTypeFormat::Plain);
    control->firePageSelected(size_t{1});
    choose(PageTypeFormat::Ruled);
    EXPECT_EQ(menuState(), entryOf(PageTypeFormat::Ruled));

    control->firePageSelected(size_t{0});
    EXPECT_EQ(menuState(), entryOf(PageTypeFormat::Plain));

    // A change that did not come from the menu, as a plugin makes it
    control->getPageBackgroundChangeController()->changeBackground({control->getCurrentPage()},
                                                                   PageType(PageTypeFormat::Graph));
    EXPECT_EQ(menuState(), entryOf(PageTypeFormat::Graph));

    control->getPageController().deletePages(control->getPageController().selectedPages());
    runMainLoop();
    EXPECT_EQ(menuState(), entryOf(PageTypeFormat::Ruled));
}

TEST_F(PageTypeMenuGtkTest, theCurrentBackgroundCanBeAppliedToAllPages) {
    makePages(3);
    choose(PageTypeFormat::Graph);

    activate(APPLY_ALL_ACTION, nullptr);
    for (const PageRef& page: pages()) {
        EXPECT_EQ(page->getBackgroundType().format, PageTypeFormat::Graph);
    }
    EXPECT_EQ(menuState(), entryOf(PageTypeFormat::Graph));
}

/// The menu for new pages holds a choice, whatever the current page looks like
TEST_F(PageTypeMenuGtkTest, theTypeForNewPagesStaysAsChosen) {
    choose(PageTypeFormat::Plain);
    activate(NEW_PAGE_ACTION, g_variant_new_uint64(entryOf(PageTypeFormat::Dotted)));
    choose(PageTypeFormat::Ruled);

    EXPECT_EQ(stateOf(NEW_PAGE_ACTION), entryOf(PageTypeFormat::Dotted));
    control->getPageBackgroundChangeController()->insertNewPage(1, false);
    runMainLoop();
    EXPECT_EQ(control->getDocument()->getPage(1)->getBackgroundType().format, PageTypeFormat::Dotted);
}

}  // namespace
