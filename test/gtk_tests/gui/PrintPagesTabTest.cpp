/*
 * Xournal++
 *
 * The thumbnails in the print dialog: in step with the dialog's own choice of pages, and gone when it closes
 *
 * @license GNU GPLv2 or later
 */

#include "control/GtkUnixPrint.h"

#ifdef XOJ_HAS_GTK_UNIX_PRINT

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <adwaita.h>
#include <cairo-pdf.h>
#include <config-dev.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../DocumentEdit.h"
#include "control/Control.h"
#include "control/PrintHandler.h"
#include "control/PrintPages.h"
#include "control/ScrollHandler.h"
#include "control/jobs/XournalScheduler.h"
#include "control/settings/Settings.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/dialog/PrintPagesTab.h"
#include "model/Document.h"
#include "model/XojPage.h"
#include "util/PathUtil.h"
#include "util/raii/GObjectSPtr.h"

#include "filesystem.h"

namespace {
using Pages = std::vector<size_t>;

void drainMainContext(int maxIterations = 300) {
    for (int i = 0; i < maxIterations && g_main_context_iteration(nullptr, false); ++i) {}
}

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

GtkWidget* findById(GtkWidget* root, const char* id) {
    if (GTK_IS_BUILDABLE(root) && g_strcmp0(gtk_buildable_get_buildable_id(GTK_BUILDABLE(root)), id) == 0) {
        return root;
    }
    for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
        if (GtkWidget* found = findById(c, id)) {
            return found;
        }
    }
    return nullptr;
}

/// Counts the critical warnings while it lives
struct CriticalCounter {
    int count = 0;
    std::vector<std::pair<const char*, guint>> handlers;
    CriticalCounter() {
        for (const char* domain: {"Gtk", "GLib", "GLib-GObject", "Adwaita"}) {
            handlers.emplace_back(domain, g_log_set_handler(
                                                  domain, G_LOG_LEVEL_CRITICAL,
                                                  +[](const char*, GLogLevelFlags, const char* message, gpointer n) {
                                                      ADD_FAILURE() << message;
                                                      ++*static_cast<int*>(n);
                                                  },
                                                  &count));
        }
    }
    ~CriticalCounter() {
        for (auto [domain, id]: handlers) {
            g_log_remove_handler(domain, id);
        }
    }
};

struct TempPdf {
    fs::path path;
    TempPdf(const char* name, int pages): path(fs::temp_directory_path() / name) {
        cairo_surface_t* s = cairo_pdf_surface_create(path.string().c_str(), 200, 260);
        cairo_t* cr = cairo_create(s);
        for (int i = 0; i < pages; ++i) {
            cairo_set_source_rgb(cr, 0.1 * (i % 10), 0.3, 0.8);
            cairo_rectangle(cr, 20, 20, 60, 60);
            cairo_fill(cr);
            cairo_show_page(cr);
        }
        cairo_destroy(cr);
        cairo_surface_destroy(s);
    }
    ~TempPdf() {
        std::error_code ec;
        fs::remove(path, ec);
    }
};

/// The print dialog as the user sees it, and what it would print
struct DialogUi {
    GtkPrintUnixDialog* dialog;

    GtkWidget* get(const char* id) const {
        GtkWidget* widget = findById(GTK_WIDGET(dialog), id);
        EXPECT_NE(widget, nullptr) << id;
        return widget;
    }
    GtkNotebook* notebook() const {
        return GTK_NOTEBOOK(gtk_widget_get_ancestor(get("exportPagePickerPane"), GTK_TYPE_NOTEBOOK));
    }
    void showPagesTab() const {
        gtk_notebook_set_current_page(notebook(), gtk_notebook_page_num(notebook(), get("exportPagePickerPane")));
        EXPECT_TRUE(waitFor([&] { return gtk_widget_get_mapped(get("exportPagePickerPane")); }));
    }
    void showGeneralTab() const {
        gtk_notebook_set_current_page(notebook(), 0);
        EXPECT_FALSE(gtk_widget_get_mapped(get("exportPagePickerPane")));
    }

    GtkWidget* card(int page) const {
        return GTK_WIDGET(gtk_flow_box_get_child_at_index(GTK_FLOW_BOX(get("exportFlowBox")), page));
    }
    /// 0-based
    Pages selection() const {
        Pages res;
        for (int i = 0; GtkWidget* c = card(i); ++i) {
            if (gtk_widget_has_css_class(gtk_flow_box_child_get_child(GTK_FLOW_BOX_CHILD(c)), "is-selected")) {
                res.push_back(static_cast<size_t>(i));
            }
        }
        return res;
    }
    /// Presses Space on the card of a page
    void toggle(int page) const {
        gtk_widget_grab_focus(card(page));
        GListModel* controllers = gtk_widget_observe_controllers(card(page));
        for (guint i = 0; i < g_list_model_get_n_items(controllers); ++i) {
            gpointer controller = g_list_model_get_item(controllers, i);
            if (GTK_IS_EVENT_CONTROLLER_KEY(controller)) {
                gboolean handled = false;
                g_signal_emit_by_name(controller, "key-pressed", GDK_KEY_space, 0U, GdkModifierType(0), &handled);
                EXPECT_TRUE(handled);
            }
            g_object_unref(controller);
        }
        g_object_unref(controllers);
    }
    void click(const char* id) const { g_signal_emit_by_name(get(id), "clicked"); }
    std::string summary() const { return gtk_label_get_text(GTK_LABEL(get("lblPickerCount"))); }

    xoj::util::GObjectSPtr<GtkPrintSettings> settings() const {
        return xoj::util::GObjectSPtr<GtkPrintSettings>(gtk_print_unix_dialog_get_settings(dialog), xoj::util::adopt);
    }
    /// What the tab General says, in the order given there
    Pages chosenInDialog(size_t pageCount, size_t currentPage) const {
        return xoj::printing::collectRange(xoj::printing::readPrintRange(settings().get()), pageCount, currentPage);
    }
    /// Stands for the user changing the page choice in the tab General
    void choose(GtkPrintPages pages, std::vector<GtkPageRange> ranges = {}) const {
        auto s = settings();
        gtk_print_settings_set_print_pages(s.get(), pages);
        if (!ranges.empty()) {
            gtk_print_settings_set_page_ranges(s.get(), ranges.data(), static_cast<int>(ranges.size()));
        }
        gtk_print_unix_dialog_set_settings(dialog, s.get());
    }
    bool canPrint() const {
        G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        return gtk_widget_get_sensitive(gtk_dialog_get_widget_for_response(GTK_DIALOG(dialog), GTK_RESPONSE_OK));
        G_GNUC_END_IGNORE_DEPRECATIONS
    }
};

class PrintPagesTabTest: public ::testing::Test {
protected:
    static constexpr size_t PAGE_COUNT = 6;
    static constexpr size_t CURRENT = 3;

    void SetUp() override {
        gtk_init();
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");

        initial.reset(gtk_print_settings_new(), xoj::util::adopt);
        gtk_print_settings_set_printer(initial.get(), "Print to File");
    }
    void TearDown() override {
        tab.reset();
        if (ui.dialog) {
            gtk_window_destroy(GTK_WINDOW(ui.dialog));
        }
        drainMainContext();
        EXPECT_EQ(criticals.count, 0);
    }

    void open() {
        ui.dialog = GTK_PRINT_UNIX_DIALOG(gtk_print_unix_dialog_new("Print", nullptr));
        gtk_print_unix_dialog_set_manual_capabilities(
                ui.dialog,
                static_cast<GtkPrintCapabilities>(GTK_PRINT_CAPABILITY_PAGE_SET | GTK_PRINT_CAPABILITY_COPIES |
                                                  GTK_PRINT_CAPABILITY_COLLATE | GTK_PRINT_CAPABILITY_REVERSE |
                                                  GTK_PRINT_CAPABILITY_SCALE));
        gtk_print_unix_dialog_set_current_page(ui.dialog, static_cast<int>(CURRENT));
        gtk_print_unix_dialog_set_settings(ui.dialog, initial.get());
        tab = std::make_unique<xoj::popup::PrintPagesTab>(ui.dialog, initial.get(), &paths, nullptr, nullptr,
                                                          PAGE_COUNT, CURRENT);
        gtk_window_present(GTK_WINDOW(ui.dialog));
        ASSERT_TRUE(waitFor([&] { return gtk_widget_get_mapped(GTK_WIDGET(ui.dialog)); }));
    }
    Pages chosenInDialog() const { return ui.chosenInDialog(PAGE_COUNT, CURRENT); }

    CriticalCounter criticals;
    GladeSearchpath paths;
    xoj::util::GObjectSPtr<GtkPrintSettings> initial;
    DialogUi ui{nullptr};
    std::unique_ptr<xoj::popup::PrintPagesTab> tab;
};

TEST_F(PrintPagesTabTest, ShowsWhatTheDialogWouldPrint) {
    open();
    ui.showPagesTab();
    EXPECT_EQ(ui.selection(), (Pages{0, 1, 2, 3, 4, 5}));
    EXPECT_EQ(ui.summary(), "6 of 6 pages");

    ui.showGeneralTab();
    ui.choose(GTK_PRINT_PAGES_CURRENT);
    ui.showPagesTab();
    EXPECT_EQ(ui.selection(), (Pages{CURRENT}));

    ui.showGeneralTab();
    ui.choose(GTK_PRINT_PAGES_RANGES, {{4, -1}, {0, 1}});
    ui.showPagesTab();
    EXPECT_EQ(ui.selection(), (Pages{0, 1, 4, 5}));
    EXPECT_EQ(ui.summary(), "4 of 6 pages");
    // Looking at the pages does not change the order in which they have been typed
    EXPECT_EQ(chosenInDialog(), (Pages{4, 5, 0, 1}));

    ui.showGeneralTab();
    ui.choose(GTK_PRINT_PAGES_ALL);
    ui.showPagesTab();
    EXPECT_EQ(ui.selection(), (Pages{0, 1, 2, 3, 4, 5}));
}

TEST_F(PrintPagesTabTest, MakesTheDialogPrintWhatIsPicked) {
    gtk_print_settings_set_reverse(initial.get(), true);
    gtk_print_settings_set_n_copies(initial.get(), 3);
    gtk_print_settings_set_collate(initial.get(), false);
    gtk_print_settings_set_scale(initial.get(), 50);
    gtk_print_settings_set(initial.get(), "xopp-unknown-to-gtk", "kept");
    open();
    ui.showPagesTab();

    ui.toggle(1);
    EXPECT_EQ(chosenInDialog(), (Pages{0, 2, 3, 4, 5}));
    EXPECT_EQ(gtk_print_settings_get_print_pages(ui.settings().get()), GTK_PRINT_PAGES_RANGES);
    EXPECT_EQ(gtk_window_get_focus(GTK_WINDOW(ui.dialog)), ui.card(1)) << "The next key belongs to the thumbnails";
    EXPECT_TRUE(gtk_widget_get_mapped(ui.get("exportPagePickerPane")));
    ui.toggle(3);
    EXPECT_EQ(chosenInDialog(), (Pages{0, 2, 4, 5}));
    ui.click("btExportSelectInvert");
    EXPECT_EQ(chosenInDialog(), (Pages{1, 3}));

    // The rest is as it was
    auto settings = ui.settings();
    EXPECT_TRUE(gtk_print_settings_get_reverse(settings.get()));
    EXPECT_EQ(gtk_print_settings_get_n_copies(settings.get()), 3);
    EXPECT_FALSE(gtk_print_settings_get_collate(settings.get()));
    EXPECT_EQ(gtk_print_settings_get_scale(settings.get()), 50);
    EXPECT_EQ(gtk_print_settings_get_page_set(settings.get()), GTK_PAGE_SET_ALL);

    ui.click("btExportSelectAll");
    EXPECT_EQ(gtk_print_settings_get_print_pages(ui.settings().get()), GTK_PRINT_PAGES_ALL);
    EXPECT_EQ(ui.selection(), (Pages{0, 1, 2, 3, 4, 5}));
}

TEST_F(PrintPagesTabTest, TellsWhichPagesOfTheSelectionThePageSetLeaves) {
    gtk_print_settings_set_page_set(initial.get(), GTK_PAGE_SET_EVEN);
    xoj::printing::writeSelection(initial.get(), {true, true, true, true, false, false});
    open();
    ui.showPagesTab();
    EXPECT_EQ(ui.selection(), (Pages{0, 1, 2, 3}));
    EXPECT_EQ(ui.summary(), "2 of 6 pages (even pages only)");
    ui.toggle(5);
    EXPECT_EQ(ui.summary(), "3 of 6 pages (even pages only)");
    EXPECT_EQ(gtk_print_settings_get_page_set(ui.settings().get()), GTK_PAGE_SET_EVEN);
}

TEST_F(PrintPagesTabTest, CannotPrintWhileNothingIsPicked) {
    open();
    ASSERT_TRUE(waitFor([&] { return ui.canPrint(); })) << "Needs GTK's printer \"Print to File\"";
    ui.showPagesTab();
    ui.toggle(0);
    EXPECT_TRUE(ui.canPrint());

    ui.click("btExportSelectNone");
    EXPECT_EQ(ui.selection(), Pages{});
    EXPECT_EQ(ui.summary(), "0 of 6 pages");
    EXPECT_FALSE(ui.canPrint());
    ui.toggle(4);
    EXPECT_TRUE(ui.canPrint());
    EXPECT_EQ(chosenInDialog(), (Pages{4}));

    // Leaving the tab without a page brings back what General says, also in the thumbnails
    ui.click("btExportSelectNone");
    ui.showGeneralTab();
    EXPECT_TRUE(ui.canPrint());
    EXPECT_EQ(chosenInDialog(), (Pages{4}));
    ui.showPagesTab();
    EXPECT_EQ(ui.selection(), (Pages{4}));
    EXPECT_TRUE(ui.canPrint());
}

/// The printer is found while the tab is on screen: that does not make the button sensitive
TEST_F(PrintPagesTabTest, CannotPrintNothingOnceThePrinterIsFound) {
    open();
    ui.showPagesTab();
    ui.click("btExportSelectNone");
    ASSERT_TRUE(waitFor([&] { return gtk_print_unix_dialog_get_selected_printer(ui.dialog) != nullptr; }));
    drainMainContext();
    EXPECT_FALSE(ui.canPrint());

    // What the dialog does when it hears of the status of the printer. It tells nobody.
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    gtk_dialog_set_response_sensitive(GTK_DIALOG(ui.dialog), GTK_RESPONSE_OK, true);
    G_GNUC_END_IGNORE_DEPRECATIONS
    EXPECT_FALSE(ui.canPrint());

    ui.toggle(2);
    EXPECT_TRUE(ui.canPrint());
}

class PrintSessionPagesTest: public ::testing::Test {
protected:
    void SetUp() override {
        gtk_init();
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        std::error_code ec;
        fs::remove(Util::getConfigFile(PRINT_CONFIG_FILE), ec);  // Of another test

        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.PrintSessionPagesTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));
        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        control->getSettings()->setAutosaveEnabled(false);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        control->openFileWithoutSavingTheCurrentDocument(pdf.path, false, -1, [](bool) {});
        window->show(nullptr);
        drainMainContext();
        ASSERT_EQ(control->getDocument()->getPageCount(), 40U);
        control->getScheduler()->start();
    }
    void TearDown() override {
        control->cancelPrintSession();
        control->getScheduler()->stop();
        drainMainContext();
        window.reset();
        drainMainContext();
        control.reset();
        g_object_unref(app);
        drainMainContext();
    }

    static DialogUi findDialog() {
        DialogUi ui{nullptr};
        GListModel* toplevels = gtk_window_get_toplevels();
        for (guint i = 0; i < g_list_model_get_n_items(toplevels); ++i) {
            gpointer window = g_list_model_get_item(toplevels, i);
            if (GTK_IS_PRINT_UNIX_DIALOG(window)) {
                ui.dialog = GTK_PRINT_UNIX_DIALOG(window);
            }
            g_object_unref(window);
        }
        return ui;
    }

    TempPdf pdf{"xopp_gtk_print_pages.pdf", 40};
    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
};

TEST_F(PrintSessionPagesTest, StartsWithTheSelectedPages) {
    control->showPrintDialog({1, 2, 5, 99});
    DialogUi ui = findDialog();
    ASSERT_NE(ui.dialog, nullptr);
    EXPECT_EQ(ui.chosenInDialog(40, 0), (Pages{1, 2, 5}));
    ui.showPagesTab();
    EXPECT_EQ(ui.selection(), (Pages{1, 2, 5}));

    // Without a selection in the sidebar, it is the current page
    control->getScrollHandler()->scrollToPage(7);
    drainMainContext();
    const size_t currentPage = control->getCurrentPageNo();
    ASSERT_GT(currentPage, 2U);
    control->printSelectedPages();
    ui = findDialog();
    ASSERT_NE(ui.dialog, nullptr);
    EXPECT_EQ(ui.chosenInDialog(40, 0), (Pages{currentPage}));

    control->print();
    ui = findDialog();
    ASSERT_NE(ui.dialog, nullptr);
    EXPECT_EQ(gtk_print_settings_get_print_pages(ui.settings().get()), GTK_PRINT_PAGES_ALL);
}

TEST_F(PrintSessionPagesTest, PaperTurnsWithThePages) {
    auto orientation = [this] {
        control->print();
        const DialogUi ui = findDialog();
        EXPECT_NE(ui.dialog, nullptr);
        return gtk_page_setup_get_orientation(gtk_print_unix_dialog_get_page_setup(ui.dialog));
    };
    EXPECT_EQ(orientation(), GTK_PAGE_ORIENTATION_PORTRAIT);
    Document* doc = control->getDocument();
    xoj::test::editDocument(*control, [&] {
        for (size_t p = 0; p < doc->getPageCount(); ++p) {
            doc->getPage(p)->setSize(260, 200);
        }
    });
    EXPECT_EQ(orientation(), GTK_PAGE_ORIENTATION_LANDSCAPE);
    xoj::test::editDocument(*control, [&] { doc->getPage(39)->setSize(200, 260); });
    EXPECT_EQ(orientation(), GTK_PAGE_ORIENTATION_PORTRAIT) << "Mixed";
}

TEST_F(PrintSessionPagesTest, ClosesCleanlyWhileTheThumbnailsAreRendered) {
    const CriticalCounter criticals;
    const std::pair<const char*, std::function<void(GtkPrintUnixDialog*)>> waysToClose[] = {
            {"cancel", [](GtkPrintUnixDialog* d) { g_signal_emit_by_name(d, "response", GTK_RESPONSE_CANCEL); }},
            {"close", [](GtkPrintUnixDialog* d) { gtk_window_close(GTK_WINDOW(d)); }},
            {"destroy", [](GtkPrintUnixDialog* d) { gtk_window_destroy(GTK_WINDOW(d)); }},
            {"cancel the session", [this](GtkPrintUnixDialog*) { control->cancelPrintSession(); }},
    };
    for (const auto& [name, close]: waysToClose) {
        for (int iterations: {0, 20, 250}) {
            SCOPED_TRACE(std::string(name) + " after " + std::to_string(iterations));
            control->print();
            const DialogUi ui = findDialog();
            ASSERT_NE(ui.dialog, nullptr);
            ui.showPagesTab();
            drainMainContext(iterations);
            close(ui.dialog);
            drainMainContext();
            EXPECT_EQ(findDialog().dialog, nullptr);
            EXPECT_FALSE(control->hasActivePrintSession());
        }
    }
    EXPECT_EQ(criticals.count, 0);
}

TEST_F(PrintSessionPagesTest, ClosingTheDocumentClosesTheDialog) {
    const CriticalCounter criticals;
    control->print();
    const DialogUi ui = findDialog();
    ASSERT_NE(ui.dialog, nullptr);
    ui.showPagesTab();
    drainMainContext(20);
    control->close([](bool) {}, /*allowDestroy=*/true, /*allowCancel=*/false, /*forceClose=*/true);
    EXPECT_EQ(findDialog().dialog, nullptr);
    drainMainContext();
    EXPECT_EQ(criticals.count, 0);
}

/// GTK destroys the dialog along with its parent, while the print session still exists
TEST_F(PrintSessionPagesTest, OutlivesItsParentWindow) {
    const CriticalCounter criticals;
    GtkWindow* parent = GTK_WINDOW(gtk_window_new());
    gtk_window_present(parent);
    auto session = PrintHandler::print(control->handToOutput(), &paths, control->getSettings(), 0, {}, parent);
    const DialogUi ui = findDialog();
    ASSERT_NE(ui.dialog, nullptr);
    ui.showPagesTab();
    drainMainContext(20);
    gtk_window_destroy(parent);
    drainMainContext();
    EXPECT_EQ(findDialog().dialog, nullptr);
    EXPECT_FALSE(session->isActive());
    session.reset();
    EXPECT_EQ(criticals.count, 0);
}

}  // namespace

#endif  // XOJ_HAS_GTK_UNIX_PRINT
