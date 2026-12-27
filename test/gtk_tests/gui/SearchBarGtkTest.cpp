/*
 * Xournal++
 *
 * GTK integration tests for the document search bar's keyboard use.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/ScrollHandler.h"
#include "control/files/DocumentOpener.h"
#include "control/jobs/XournalScheduler.h"
#include "control/pages/PageController.h"
#include "control/settings/Settings.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/SearchBar.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/Text.h"
#include "model/XojPage.h"

#include "DocumentEdit.h"
#include "filesystem.h"

namespace {

/// Three pages with "needle" once each and a blank one; "apple" is nowhere. No test waits for GtkSearchEntry's
/// "search-changed" delay.
class SearchBarGtkTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.SearchBarTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));
        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        control->getSettings()->setAutosaveEnabled(false);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        window->show(nullptr);
        pump();

        // Through Control, so that each page gets its view (which is what the search looks at)
        Document* doc = control->getDocument();
        for (size_t i = 0; i < 3; ++i) {
            auto page = std::make_shared<XojPage>(595, 842);
            auto text = std::make_unique<Text>();
            text->setFont(XojFont("Sans", 12));
            text->setText("needle");
            text->move(100, 100);
            page->getSelectedLayer()->addElement(xoj::test::writeTo(*page->getSelectedLayer()), std::move(text));
            control->getPageController().insertPage(page, i, false);
        }
        // The blank page the new document came with is now the fourth; start on the first
        control->getScrollHandler()->goToFirstPage();
        ASSERT_EQ(doc->getPageCount(), 4U);
        pump();

        control->getSearchBar()->showSearchBar(true);
        entry = window->get("searchTextField");
        for (GtkWidget* c = gtk_widget_get_first_child(entry); c; c = gtk_widget_get_next_sibling(c)) {
            if (GTK_IS_TEXT(c)) {
                innerText = c;
            }
        }
        ASSERT_NE(innerText, nullptr);
    }

    void TearDown() override {
        if (control) {
            control->getScheduler()->stop();
            pump();
        }
        if (window) {
            gtk_window_set_focus(GTK_WINDOW(window->getWindow()), nullptr);
            gtk_widget_set_visible(window->getWindow(), false);
            pump();
        }
        window.reset();
        control.reset();
        g_clear_object(&app);
        pump();
    }

    /// Runs what is ready now; waits for no timer.
    static void pump() {
        while (g_main_context_iteration(nullptr, false)) {}
    }

    void type(const char* text) { gtk_editable_set_text(GTK_EDITABLE(entry), text); }
    /// The delayed signal, without the delay.
    void letSearchCatchUp() { g_signal_emit_by_name(entry, "search-changed"); }
    /// What GtkText's own key binding does for Enter (and keypad Enter).
    void pressEnter() { g_signal_emit_by_name(innerText, "activate"); }
    std::string state() { return gtk_label_get_text(GTK_LABEL(window->get("lbSearchState"))); }
    bool entryHasFocus() {
        GtkWidget* focus = gtk_window_get_focus(GTK_WINDOW(window->getWindow()));
        return focus == innerText;
    }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
    GtkWidget* entry = nullptr;
    GtkWidget* innerText = nullptr;
};

TEST_F(SearchBarGtkTest, EnterGoesToTheNextMatchAndKeepsTheFocus) {
    type("needle");
    letSearchCatchUp();
    pressEnter();
    EXPECT_EQ(state(), "Text found once on page 1");
    pressEnter();
    EXPECT_EQ(state(), "Text found once on page 2");
    EXPECT_TRUE(entryHasFocus());
}

TEST_F(SearchBarGtkTest, EnterRightAfterTypingSearchesTheNewText) {
    type("apple");
    letSearchCatchUp();
    type("needle");
    pressEnter();
    EXPECT_EQ(state(), "Text found once on page 1") << "the match on the current page was skipped";

    letSearchCatchUp();  // arrives after Enter: it must not start over
    pressEnter();
    EXPECT_EQ(state(), "Text found once on page 2");
}

TEST_F(SearchBarGtkTest, ClearingTheTextAfterReopeningClearsTheOldResult) {
    type("apple");
    letSearchCatchUp();
    ASSERT_EQ(state(), "Text not found");
    ASSERT_TRUE(gtk_widget_has_css_class(entry, "error"));
    control->getSearchBar()->showSearchBar(false);
    control->getSearchBar()->showSearchBar(true);

    type("");
    letSearchCatchUp();
    EXPECT_EQ(state(), "");
    EXPECT_FALSE(gtk_widget_has_css_class(entry, "error"));
}

}  // namespace
