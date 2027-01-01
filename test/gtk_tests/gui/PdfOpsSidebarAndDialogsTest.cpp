/*
 * Xournal++
 *
 * GTK4 integration tests for redesigned Pages & Layers sidebars, ImportPdfPagesDialog, and ExportDialog visual picker.
 *
 * @license GNU GPLv2 or later
 */

#include <cmath>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <adwaita.h>
#include <cairo-pdf.h>
#include <cairo.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/exportformat/ExportFormatRegistry.h"
#include "control/jobs/ExportParameters.h"
#include "control/layer/LayerController.h"
#include "control/settings/Settings.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/dialog/ExportDialog.h"
#include "gui/dialog/ImportPdfPagesDialog.h"
#include "gui/dialog/backgroundSelect/PdfPagesDialog.h"
#include "gui/sidebar/previews/layer/SidebarPreviewLayers.h"
#include "gui/sidebar/previews/page/SidebarPreviewPages.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/XojPage.h"
#include "util/PopupWindowWrapper.h"

#include "filesystem.h"

namespace {

void drainMainContext(int maxIterations = 250) {
    for (int i = 0; i < maxIterations && g_main_context_iteration(nullptr, false); ++i) {}
}

struct TempPdf {
    fs::path path;
    explicit TempPdf(const char* name, size_t pages): path(fs::temp_directory_path() / name) {
        cairo_surface_t* s = cairo_pdf_surface_create(reinterpret_cast<const char*>(path.u8string().c_str()), 200, 260);
        cairo_t* cr = cairo_create(s);
        for (size_t i = 0; i < pages; ++i) {
            cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
            cairo_rectangle(cr, 0, 0, 200, 260);
            cairo_fill(cr);
            cairo_set_source_rgb(cr, 0.1 * static_cast<double>(i % 10), 0.3, 0.8);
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

/// The first widget below root (or root itself) for which the predicate holds
template <class Predicate>
GtkWidget* findWidget(GtkWidget* root, const Predicate& matches) {
    if (matches(root)) {
        return root;
    }
    for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
        if (GtkWidget* found = findWidget(c, matches)) {
            return found;
        }
    }
    return nullptr;
}

/// The widgets of a dialog, by their id in the .ui file
struct DialogWidgets {
    GtkWindow* window;

    GtkWidget* get(const char* id) const {
        GtkWidget* widget = findWidget(GTK_WIDGET(window), [id](GtkWidget* w) {
            return GTK_IS_BUILDABLE(w) && g_strcmp0(gtk_buildable_get_buildable_id(GTK_BUILDABLE(w)), id) == 0;
        });
        EXPECT_NE(widget, nullptr) << id;
        return widget;
    }
    void click(const char* id) const { g_signal_emit_by_name(get(id), "clicked"); }
    void type(const char* id, const char* text) const { gtk_editable_set_text(GTK_EDITABLE(get(id)), text); }
    std::string text(const char* id) const { return gtk_editable_get_text(GTK_EDITABLE(get(id))); }
    std::string label(const char* id) const { return gtk_label_get_text(GTK_LABEL(get(id))); }
    bool sensitive(const char* id) const { return gtk_widget_get_sensitive(get(id)); }
    bool active(const char* id) const { return gtk_check_button_get_active(GTK_CHECK_BUTTON(get(id))); }

    GtkWidget* card(const char* flowBox, int page) const {
        return GTK_WIDGET(gtk_flow_box_get_child_at_index(GTK_FLOW_BOX(get(flowBox)), page));
    }
    bool isSelected(const char* flowBox, int page) const {
        return gtk_widget_has_css_class(gtk_flow_box_child_get_child(GTK_FLOW_BOX_CHILD(card(flowBox, page))),
                                        "is-selected");
    }
    std::vector<bool> selection(const char* flowBox) const {
        std::vector<bool> res;
        for (int i = 0; gtk_flow_box_get_child_at_index(GTK_FLOW_BOX(get(flowBox)), i); ++i) {
            res.push_back(isSelected(flowBox, i));
        }
        return res;
    }
    /// Presses Space on the card of a page, as the user would
    void toggle(const char* flowBox, int page, GdkModifierType modifiers = GdkModifierType(0)) const {
        GListModel* controllers = gtk_widget_observe_controllers(card(flowBox, page));
        for (guint i = 0; i < g_list_model_get_n_items(controllers); ++i) {
            gpointer controller = g_list_model_get_item(controllers, i);
            if (GTK_IS_EVENT_CONTROLLER_KEY(controller)) {
                gboolean handled = false;
                g_signal_emit_by_name(controller, "key-pressed", GDK_KEY_space, 0U, modifiers, &handled);
                EXPECT_TRUE(handled);
            }
            g_object_unref(controller);
        }
        g_object_unref(controllers);
    }
};

/// Counts the critical warnings of GTK and GLib while it lives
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

std::vector<bool> pagesSelected(std::initializer_list<int> bits) {
    std::vector<bool> res;
    for (int bit: bits) {
        res.push_back(bit != 0);
    }
    return res;
}

class PdfOpsGtkTest: public ::testing::Test {
protected:
    void SetUp() override {
        gladePath = std::make_unique<GladeSearchpath>();
        gladePath->addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        gladePath->addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        gtk_init();
        adw_init();
    }

    std::unique_ptr<GladeSearchpath> gladePath;
};

TEST_F(PdfOpsGtkTest, ImportPdfPagesDialogSyncsRangeAndGridAndClosesMidRender) {
    TempPdf pdf("xopp_gtk_import_dialog.pdf", 6);
    std::optional<xoj::popup::ImportPdfPagesSelection> result;

    {
        xoj::popup::ImportPdfPagesDialog dlg(
                gladePath.get(), pdf.path,
                [&](const xoj::popup::ImportPdfPagesSelection& selection) { result = selection; });
        const DialogWidgets ui{dlg.getWindow()};
        gtk_window_present(dlg.getWindow());
        drainMainContext();

        EXPECT_EQ(ui.selection("flowBox"), pagesSelected({1, 1, 1, 1, 1, 1}));
        EXPECT_EQ(ui.text("entryRange"), "1-6");
        EXPECT_TRUE(ui.sensitive("btInsert"));

        // Grid -> entry
        ui.toggle("flowBox", 1);
        EXPECT_EQ(ui.text("entryRange"), "1, 3-6");
        ui.toggle("flowBox", 4, GDK_SHIFT_MASK);
        EXPECT_EQ(ui.text("entryRange"), "1, 6") << "Shift gives the range the state of the page toggled before";

        // Entry -> grid
        ui.type("entryRange", "2-4");
        EXPECT_EQ(ui.selection("flowBox"), pagesSelected({0, 1, 1, 1, 0, 0}));
        EXPECT_TRUE(ui.sensitive("btInsert"));

        ui.type("entryRange", "99");
        EXPECT_FALSE(ui.sensitive("btInsert"));

        ui.click("btSelectNone");
        EXPECT_EQ(ui.selection("flowBox"), pagesSelected({0, 0, 0, 0, 0, 0}));
        EXPECT_FALSE(ui.sensitive("btInsert"));
        ui.click("btSelectInvert");
        EXPECT_EQ(ui.selection("flowBox"), pagesSelected({1, 1, 1, 1, 1, 1}));
        ui.click("btSelectNone");
        ui.click("btSelectAll");
        EXPECT_EQ(ui.text("entryRange"), "1-6");
        ui.type("entryRange", "5, 1, 3");
        EXPECT_FALSE(result.has_value());

        // Confirm while the thumbnails are being rendered
        ui.click("btInsert");
        drainMainContext();
    }

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->pages, (std::vector<size_t>{0, 2, 4}));
}

TEST_F(PdfOpsGtkTest, ExportDialogThreeWaySyncPreselectionAndFormatSensitivity) {
    const xoj::exporting::ExportFormatRegistry formats;
    std::unique_ptr<ExportParameters> outParams;
    {
        xoj::popup::ExportDialog dlg(
                gladePath.get(), formats, 2, 5, false,
                [&](std::unique_ptr<ExportParameters> p) { outParams = std::move(p); }, nullptr, nullptr,
                std::vector<size_t>{1, 3, 4});
        const DialogWidgets ui{dlg.getWindow()};
        const char* grid = "exportFlowBox";
        EXPECT_TRUE(gtk_widget_get_visible(ui.get("exportPagePickerPane")));
        EXPECT_TRUE(ui.active("rdRangePages"));
        EXPECT_EQ(ui.text("txtPages"), "2, 4-5");
        EXPECT_EQ(ui.selection(grid), pagesSelected({0, 1, 0, 1, 1}));
        EXPECT_EQ(ui.label("lblPickerCount"), "3 of 5 pages");

        ui.toggle(grid, 0);
        EXPECT_EQ(ui.text("txtPages"), "1-2, 4-5");
        EXPECT_EQ(ui.label("lblPickerCount"), "4 of 5 pages");

        // XOJ (index 3) exports everything, whatever is selected
        ui.click("btExportSelectNone");
        EXPECT_FALSE(ui.sensitive("btOk"));
        adw_combo_row_set_selected(ADW_COMBO_ROW(ui.get("cbtExportFormat")), 3);
        EXPECT_FALSE(ui.sensitive("groupPages"));
        EXPECT_TRUE(ui.sensitive("btOk"));
        EXPECT_EQ(ui.label("lblPickerCount"), "Exports all pages");

        adw_combo_row_set_selected(ADW_COMBO_ROW(ui.get("cbtExportFormat")), 0);
        EXPECT_TRUE(ui.sensitive("groupPages"));
        EXPECT_FALSE(ui.sensitive("btOk"));

        ui.click("btExportSelectAll");
        EXPECT_TRUE(ui.active("rdRangeAll"));
        EXPECT_EQ(ui.text("txtPages"), "");
        EXPECT_EQ(ui.selection(grid), pagesSelected({1, 1, 1, 1, 1}));
        EXPECT_TRUE(ui.sensitive("btOk"));

        // Radio rows -> grid
        gtk_check_button_set_active(GTK_CHECK_BUTTON(ui.get("rdRangeCurrent")), true);
        EXPECT_EQ(ui.selection(grid), pagesSelected({0, 1, 0, 0, 0}));

        // Entry -> radio rows and grid
        ui.type("txtPages", "3-4");
        EXPECT_TRUE(ui.active("rdRangePages"));
        EXPECT_EQ(ui.selection(grid), pagesSelected({0, 0, 1, 1, 0}));
        // An unfinished range leaves the thumbnails as they are
        int end = 3;
        gtk_editable_insert_text(GTK_EDITABLE(ui.get("txtPages")), "-", -1, &end);
        EXPECT_FALSE(ui.sensitive("btOk"));
        EXPECT_EQ(ui.selection(grid), pagesSelected({0, 0, 1, 1, 0}));
        drainMainContext();
    }
    EXPECT_EQ(outParams, nullptr);
}

/// What is exported is the range as typed, not the selection of the thumbnails
TEST_F(PdfOpsGtkTest, ExportDialogExportsTheRangeAsTyped) {
    const xoj::exporting::ExportFormatRegistry formats;
    std::unique_ptr<ExportParameters> outParams;
    xoj::popup::ExportDialog dlg(gladePath.get(), formats, 1, 5, false,
                                 [&](std::unique_ptr<ExportParameters> p) { outParams = std::move(p); });
    const DialogWidgets ui{dlg.getWindow()};
    gtk_window_present(dlg.getWindow());
    drainMainContext();
    ui.type("txtPages", "3-4, 1, 3");
    ui.click("btOk");
    drainMainContext();

    ASSERT_TRUE(outParams);
    std::vector<std::pair<size_t, size_t>> ranges;
    for (const auto& r: outParams->pageRanges) {
        ranges.emplace_back(r.first, r.last);
    }
    EXPECT_EQ(ranges, (std::vector<std::pair<size_t, size_t>>{{2, 3}, {0, 0}, {2, 2}}));
}

/// The popup is destroyed along with its window: the thumbnails must cope with that, mid-render
TEST_F(PdfOpsGtkTest, DialogsOfADocumentCloseCleanlyWhileRendering) {
    TempPdf pdf("xopp_gtk_close.pdf", 40);
    DocumentHandler handler;
    Document doc(&handler);
    ASSERT_TRUE(doc.readPdf(pdf.path, true, true));
    const CriticalCounter criticals;
    const xoj::exporting::ExportFormatRegistry formats;

    for (int iterations: {0, 20, 250}) {
        xoj::popup::PopupWindowWrapper<xoj::popup::ExportDialog> exportPopup(
                gladePath.get(), formats, 1, doc.getPageCount(), true, [](std::unique_ptr<ExportParameters>) {}, &doc);
        GtkWindow* exportWindow = exportPopup.getPopup()->getWindow();
        exportPopup.show(nullptr);
        drainMainContext(iterations);
        gtk_window_close(exportWindow);
        drainMainContext();

        xoj::popup::PopupWindowWrapper<xoj::popup::ImportPdfPagesDialog> importPopup(
                gladePath.get(), pdf.path, [](const xoj::popup::ImportPdfPagesSelection&) {});
        GtkWindow* importWindow = importPopup.getPopup()->getWindow();
        importPopup.show(nullptr);
        drainMainContext(iterations);
        gtk_window_close(importWindow);
        drainMainContext();
    }
    EXPECT_EQ(criticals.count, 0);
}

/// The thumbnails of the background pickers outlive neither their window nor complain about it
TEST_F(PdfOpsGtkTest, PdfBackgroundPickerClosesCleanly) {
    TempPdf pdf("xopp_gtk_bg_picker.pdf", 3);
    DocumentHandler handler;
    Document doc(&handler);
    ASSERT_TRUE(doc.readPdf(pdf.path, true, true));
    Settings settings{fs::temp_directory_path() / "xopp_gtk_bg_picker.xml"};
    const CriticalCounter criticals;

    xoj::popup::PopupWindowWrapper<PdfPagesDialog> popup(gladePath.get(), &doc, &settings, [](size_t) {});
    GtkWindow* window = popup.getPopup()->getWindow();
    popup.show(nullptr);
    drainMainContext();
    gtk_window_close(window);
    drainMainContext();
    EXPECT_EQ(criticals.count, 0);
}

TEST_F(PdfOpsGtkTest, ExportDialogScrollsToTheFirstSelectedPage) {
    const xoj::exporting::ExportFormatRegistry formats;
    xoj::popup::ExportDialog dlg(
            gladePath.get(), formats, 1, 60, false, [](std::unique_ptr<ExportParameters>) {}, nullptr, nullptr,
            std::vector<size_t>{47, 45});
    const DialogWidgets ui{dlg.getWindow()};
    gtk_window_present(dlg.getWindow());
    GtkWidget* scroller = ui.get("exportPickerScroll");
    graphene_rect_t bounds{};
    const auto inView = [&] {
        return gtk_widget_compute_bounds(ui.card("exportFlowBox", 45), scroller, &bounds) && bounds.origin.y >= -1.0F &&
               bounds.origin.y + bounds.size.height <= static_cast<float>(gtk_widget_get_height(scroller)) + 1.0F;
    };
    const gint64 start = g_get_monotonic_time();
    const guint wakeUp = g_timeout_add(10, +[](gpointer) -> gboolean { return G_SOURCE_CONTINUE; }, nullptr);
    // Half a second in any case, so that a later layout cannot scroll away again; longer on a loaded computer
    while (g_get_monotonic_time() < start + 500000 || (!inView() && g_get_monotonic_time() < start + 10000000)) {
        g_main_context_iteration(nullptr, true);
    }
    g_source_remove(wakeUp);

    ASSERT_TRUE(gtk_widget_compute_bounds(ui.card("exportFlowBox", 45), scroller, &bounds));
    EXPECT_GE(bounds.origin.y, -1.0F);
    EXPECT_LE(bounds.origin.y + bounds.size.height, static_cast<float>(gtk_widget_get_height(scroller)) + 1.0F);
}

TEST_F(PdfOpsGtkTest, ExportDialogHidesPickerForSinglePageDocument) {
    const xoj::exporting::ExportFormatRegistry formats;
    xoj::popup::ExportDialog dlg(gladePath.get(), formats, 1, 1, false, [](std::unique_ptr<ExportParameters>) {});
    const DialogWidgets ui{dlg.getWindow()};
    EXPECT_FALSE(gtk_widget_get_visible(ui.get("exportPagePickerPane")));
    EXPECT_FALSE(gtk_widget_get_visible(ui.get("groupPages")));
    EXPECT_TRUE(ui.sensitive("btOk"));

    // The settings take the whole width
    gtk_window_present(dlg.getWindow());
    drainMainContext();
    EXPECT_EQ(gtk_widget_get_width(ui.get("settingsScroll")),
              gtk_widget_get_width(gtk_widget_get_parent(ui.get("settingsScroll"))));
}

/// The count is that of the thumbnails, which an unfinished range leaves as they are
TEST_F(PdfOpsGtkTest, ExportDialogCountMatchesTheThumbnailsForAnInvalidRange) {
    const xoj::exporting::ExportFormatRegistry formats;
    xoj::popup::ExportDialog dlg(gladePath.get(), formats, 1, 5, false, [](std::unique_ptr<ExportParameters>) {});
    const DialogWidgets ui{dlg.getWindow()};
    ui.type("txtPages", "3-4");
    // Not type(): that empties the entry first
    int end = 3;
    gtk_editable_insert_text(GTK_EDITABLE(ui.get("txtPages")), ", x", -1, &end);
    EXPECT_FALSE(ui.sensitive("btOk"));
    EXPECT_EQ(ui.selection("exportFlowBox"), pagesSelected({0, 0, 1, 1, 0}));
    EXPECT_EQ(ui.label("lblPickerCount"), "2 of 5 pages");
}

TEST_F(PdfOpsGtkTest, ImportPdfPagesDialogReplacesThePickerByTheErrorOfABrokenPdf) {
    const fs::path path = fs::temp_directory_path() / "xopp_gtk_broken.pdf";
    ASSERT_TRUE(g_file_set_contents(path.string().c_str(), "not a pdf", -1, nullptr));
    xoj::popup::ImportPdfPagesDialog dlg(gladePath.get(), path, [](const xoj::popup::ImportPdfPagesSelection&) {});
    const DialogWidgets ui{dlg.getWindow()};
    gtk_window_present(dlg.getWindow());
    drainMainContext();
    EXPECT_FALSE(ui.sensitive("btInsert"));
    EXPECT_FALSE(gtk_widget_get_mapped(ui.get("entryRange")));
    GtkWidget* page = ui.get("loadErrorPage");
    EXPECT_TRUE(gtk_widget_get_mapped(page));
    EXPECT_STRNE(adw_status_page_get_description(ADW_STATUS_PAGE(page)), "");
    fs::remove(path);
}

}  // namespace
