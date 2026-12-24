/*
 * Xournal++
 *
 * The paper orientation in the print dialog: that of the pages to print, unless the user chooses another one
 *
 * @license GNU GPLv2 or later
 */

#include "control/GtkUnixPrint.h"

#ifdef XOJ_HAS_GTK_UNIX_PRINT

#include <functional>
#include <memory>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/PrintPages.h"
#include "gui/dialog/PrintOrientation.h"
#include "util/raii/GObjectSPtr.h"

namespace {
constexpr auto PORTRAIT = GTK_PAGE_ORIENTATION_PORTRAIT;
constexpr auto LANDSCAPE = GTK_PAGE_ORIENTATION_LANDSCAPE;

/// Runs the main loop until the condition holds
bool waitFor(const std::function<bool()>& condition) {
    const gint64 end = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
    const guint wakeUp = g_timeout_add(5, +[](gpointer) -> gboolean { return G_SOURCE_CONTINUE; }, nullptr);
    bool res = condition();
    while (!res && g_get_monotonic_time() < end) {
        g_main_context_iteration(nullptr, true);
        res = condition();
    }
    g_source_remove(wakeUp);
    return res;
}

class PrintOrientationTest: public ::testing::Test {
protected:
    void SetUp() override {
        gtk_init();
        initial.reset(gtk_print_settings_new(), xoj::util::adopt);
        gtk_print_settings_set_printer(initial.get(), "Print to File");
    }
    void TearDown() override {
        orientation.reset();
        gtk_window_destroy(GTK_WINDOW(dialog));
    }

    /// The current page is the first one
    void open(std::vector<bool> pageIsLandscape) {
        dialog = GTK_PRINT_UNIX_DIALOG(gtk_print_unix_dialog_new("Print", nullptr));
        gtk_print_unix_dialog_set_embed_page_setup(dialog, true);
        orientation =
                std::make_unique<xoj::popup::PrintOrientation>(dialog, initial.get(), std::move(pageIsLandscape), 0);
        gtk_print_unix_dialog_set_settings(dialog, initial.get());
        dropDown = GTK_WIDGET(
                gtk_widget_get_template_child(GTK_WIDGET(dialog), GTK_TYPE_PRINT_UNIX_DIALOG, "orientation_combo"));
        ASSERT_TRUE(GTK_IS_DROP_DOWN(dropDown)) << "GTK has renamed it";
        gtk_window_present(GTK_WINDOW(dialog));
    }
    void waitForPrinter() const {
        ASSERT_TRUE(waitFor([&] { return gtk_print_unix_dialog_get_selected_printer(dialog) != nullptr; }));
    }
    /// Stands for the user changing the choice of pages. These are 0-based.
    void choose(GtkPrintPages pages, std::vector<GtkPageRange> ranges = {}) const {
        xoj::util::GObjectSPtr<GtkPrintSettings> s(gtk_print_unix_dialog_get_settings(dialog), xoj::util::adopt);
        gtk_print_settings_set_print_pages(s.get(), pages);
        if (!ranges.empty()) {
            gtk_print_settings_set_page_ranges(s.get(), ranges.data(), static_cast<int>(ranges.size()));
        }
        gtk_print_unix_dialog_set_settings(dialog, s.get());
    }
    void showOrientation() const {
        GtkNotebook* notebook = GTK_NOTEBOOK(gtk_widget_get_ancestor(dropDown, GTK_TYPE_NOTEBOOK));
        for (int i = 0; i < gtk_notebook_get_n_pages(notebook); ++i) {
            if (gtk_widget_is_ancestor(dropDown, gtk_notebook_get_nth_page(notebook, i))) {
                gtk_notebook_set_current_page(notebook, i);
            }
        }
        EXPECT_TRUE(waitFor([&] { return gtk_widget_get_mapped(dropDown); }));
    }
    void showGeneral() const {
        gtk_notebook_set_current_page(GTK_NOTEBOOK(gtk_widget_get_ancestor(dropDown, GTK_TYPE_NOTEBOOK)), 0);
        EXPECT_FALSE(gtk_widget_get_mapped(dropDown));
    }
    GtkPageOrientation shown() const {
        return static_cast<GtkPageOrientation>(gtk_drop_down_get_selected(GTK_DROP_DOWN(dropDown)));
    }
    GtkPageOrientation used() const {
        return gtk_page_setup_get_orientation(gtk_print_unix_dialog_get_page_setup(dialog));
    }

    xoj::util::GObjectSPtr<GtkPrintSettings> initial;
    GtkPrintUnixDialog* dialog = nullptr;
    GtkWidget* dropDown = nullptr;
    std::unique_ptr<xoj::popup::PrintOrientation> orientation;
};

TEST_F(PrintOrientationTest, StartsWithThatOfThePages) {
    const std::pair<std::vector<bool>, GtkPageOrientation> documents[] = {
            {{true}, LANDSCAPE},
            {{false}, PORTRAIT},
            {{true, true, true}, LANDSCAPE},
            {{true, false, true}, PORTRAIT},  // Mixed
    };
    for (const auto& [pageIsLandscape, expected]: documents) {
        SCOPED_TRACE(::testing::PrintToString(pageIsLandscape));
        open(pageIsLandscape);
        EXPECT_EQ(shown(), expected) << "Before the printer is found";
        waitForPrinter();
        EXPECT_EQ(shown(), expected);
        EXPECT_EQ(used(), expected);
        // The paper is still the default one
        xoj::util::GObjectSPtr<GtkPageSetup> defaultSetup(gtk_page_setup_new(), xoj::util::adopt);
        EXPECT_TRUE(gtk_paper_size_is_equal(gtk_page_setup_get_paper_size(gtk_print_unix_dialog_get_page_setup(dialog)),
                                            gtk_page_setup_get_paper_size(defaultSetup.get())));
        if (&pageIsLandscape != &std::end(documents)[-1].first) {
            TearDown();
        }
    }
}

TEST_F(PrintOrientationTest, OnlyThePagesToPrintCount) {
    xoj::printing::writeSelection(initial.get(), {false, true, true, false});
    open({false, true, true, false});
    waitForPrinter();
    EXPECT_EQ(shown(), LANDSCAPE);
    EXPECT_EQ(used(), LANDSCAPE);
}

TEST_F(PrintOrientationTest, FollowsTheChoiceOfPages) {
    open({true, false, true, true});
    waitForPrinter();
    showOrientation();
    EXPECT_EQ(shown(), PORTRAIT);

    const std::pair<std::function<void()>, GtkPageOrientation> choices[] = {
            {[&] { choose(GTK_PRINT_PAGES_RANGES, {{2, 3}}); }, LANDSCAPE},
            {[&] { choose(GTK_PRINT_PAGES_RANGES, {{1, 3}}); }, PORTRAIT},
            {[&] { choose(GTK_PRINT_PAGES_CURRENT); }, LANDSCAPE},
            {[&] { choose(GTK_PRINT_PAGES_ALL); }, PORTRAIT},
    };
    for (const auto& [apply, expected]: choices) {
        showGeneral();
        apply();
        showOrientation();
        EXPECT_EQ(shown(), expected);
        EXPECT_EQ(used(), expected);
    }

    // Printing without another look at the orientation
    showGeneral();
    choose(GTK_PRINT_PAGES_RANGES, {{2, 3}});
    orientation->update();
    EXPECT_EQ(used(), LANDSCAPE);
}

TEST_F(PrintOrientationTest, KeepsTheChoiceOfTheUser) {
    open({true, false, true, true});
    waitForPrinter();
    showOrientation();
    gtk_drop_down_set_selected(GTK_DROP_DOWN(dropDown), GTK_PAGE_ORIENTATION_REVERSE_LANDSCAPE);
    ASSERT_EQ(used(), GTK_PAGE_ORIENTATION_REVERSE_LANDSCAPE);

    showGeneral();
    choose(GTK_PRINT_PAGES_RANGES, {{2, 3}});
    showOrientation();
    orientation->update();
    EXPECT_EQ(shown(), GTK_PAGE_ORIENTATION_REVERSE_LANDSCAPE);
    EXPECT_EQ(used(), GTK_PAGE_ORIENTATION_REVERSE_LANDSCAPE);
}
}  // namespace

#endif  // XOJ_HAS_GTK_UNIX_PRINT
