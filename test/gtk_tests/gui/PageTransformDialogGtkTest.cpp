/*
 * Xournal++
 *
 * GTK4 integration tests for the dialog that resizes and rotates pages, and for the paper format dialog
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <adwaita.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../control/ToolFixture.h"
#include "control/Control.h"
#include "control/pages/PageController.h"
#include "control/settings/Settings.h"
#include "gui/dialog/FormatDialog.h"
#include "gui/dialog/PageTransformDialog.h"
#include "model/Document.h"
#include "model/DocumentChangeType.h"
#include "model/Layer.h"
#include "model/PageTransform.h"
#include "model/XojPage.h"
#include "undo/UndoRedoHandler.h"

#include "DocumentEdit.h"
#include "SpeedLimit.h"
#include "config-features.h"

using xoj::PageChange;

namespace {

constexpr double POINTS_PER_CM = 28.346;  // As in FormatDefinitions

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
struct Widgets {
    GtkWindow* window;

    GtkWidget* get(const char* id) const {
        GtkWidget* widget = findWidget(GTK_WIDGET(window), [id](GtkWidget* w) {
            return GTK_IS_BUILDABLE(w) && g_strcmp0(gtk_buildable_get_buildable_id(GTK_BUILDABLE(w)), id) == 0;
        });
        EXPECT_NE(widget, nullptr) << id;
        return widget;
    }
    void click(const char* id) const { g_signal_emit_by_name(get(id), "clicked"); }
    std::string label(const char* id) const { return gtk_label_get_text(GTK_LABEL(get(id))); }
    std::string subtitle(const char* id) const { return adw_action_row_get_subtitle(ADW_ACTION_ROW(get(id))); }
    bool visible(const char* id) const { return gtk_widget_get_visible(get(id)); }
    bool sensitive(const char* id) const { return gtk_widget_get_sensitive(get(id)); }
    double number(const char* id) const { return adw_spin_row_get_value(ADW_SPIN_ROW(get(id))); }
    void type(const char* id, double value) const { adw_spin_row_set_value(ADW_SPIN_ROW(get(id)), value); }
    void activate(const char* id, bool on = true) const {
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(get(id)), on);
    }
    guint chosen(const char* id) const { return adw_combo_row_get_selected(ADW_COMBO_ROW(get(id))); }
    std::string chosenText(const char* id) const {
        auto* item = adw_combo_row_get_selected_item(ADW_COMBO_ROW(get(id)));
        return item ? gtk_string_object_get_string(GTK_STRING_OBJECT(item)) : "";
    }
    void choose(const char* id, const std::string& text) const {
        auto* row = ADW_COMBO_ROW(get(id));
        auto* model = adw_combo_row_get_model(row);
        for (guint i = 0; i < g_list_model_get_n_items(model); ++i) {
            auto* item = GTK_STRING_OBJECT(g_list_model_get_item(model, i));
            const bool same = text == gtk_string_object_get_string(item);
            g_object_unref(item);
            if (same) {
                adw_combo_row_set_selected(row, i);
                return;
            }
        }
        ADD_FAILURE() << "no entry " << text;
    }
};

class PageTransformDialogTest: public ::testing::Test {
protected:
    void SetUp() override {
        fixture.setUp();
        fixture.control->getSettings()->setSizeUnitIndex(0);
        // The PDF page of 595 x 842, a landscape page with notes, and one without
        auto annotated = std::make_shared<XojPage>(400.0, 300.0);
        auto stroke = std::make_unique<Stroke>();
        stroke->setWidth(2);
        stroke->addPoint(Point(300, 200));
        stroke->addPoint(Point(380, 280));
        annotated->getLayers().front()->addElement(xoj::test::writeTo(*annotated->getLayers().front()),
                                                   std::move(stroke));
        for (const auto& page: {annotated, std::make_shared<XojPage>(400.0, 300.0)}) {
            fixture.control->getPageController().insertPage(page, doc().getPageCount(), false);
        }
        ToolFixture::pump();
        fixture.control->getUndoRedoHandler()->clearContents();
        ASSERT_EQ(doc().getPageCount(), 3U);
    }
    void TearDown() override {
        dialog.reset();
        fixture.tearDown();
    }

    Document& doc() const { return *fixture.control->getDocument(); }

    Widgets open(size_t page, std::vector<size_t> selected = {}) {
        result.reset();
        dialog.reset();
        dialog = std::make_unique<xoj::popup::PageTransformDialog>(
                &fixture.paths, fixture.control->getSettings(), &doc(), page, std::move(selected),
                [this](const std::vector<size_t>& pages, const PageChange& change) { result.emplace(pages, change); });
        gtk_window_present(dialog->getWindow());
        ToolFixture::pump();
        return {dialog->getWindow()};
    }
    void apply(const Widgets& ui) {
        ui.click("btOk");
        EXPECT_FALSE(result) << "only once the window is closed";
        ToolFixture::pump();
        ASSERT_TRUE(result);
    }

    ToolFixture fixture;
    std::unique_ptr<xoj::popup::PageTransformDialog> dialog;
    std::optional<std::pair<std::vector<size_t>, PageChange>> result;
};

}  // namespace

TEST_F(PageTransformDialogTest, OpensWithThePageAsItIs) {
    const auto ui = open(1);
    EXPECT_NEAR(ui.number("spinWidth"), 400 / POINTS_PER_CM, 0.01);
    EXPECT_NEAR(ui.number("spinHeight"), 300 / POINTS_PER_CM, 0.01);
    EXPECT_NEAR(ui.number("spinScale"), 100, 0.01);
    EXPECT_EQ(ui.chosenText("cbTemplate"), "Custom");
    EXPECT_EQ(ui.chosenText("cbRatio"), "Free");
    EXPECT_EQ(ui.chosenText("cbPages"), "This page (2)");
    EXPECT_EQ(ui.chosenText("cbFit"), "Keep its size");
    EXPECT_FALSE(ui.visible("notes"));
    EXPECT_FALSE(ui.visible("txtPages"));
    apply(ui);
    EXPECT_EQ(result->first, (std::vector<size_t>{1}));
    EXPECT_TRUE(result->second.forPage({400, 300}).isIdentityFor({400, 300}));
}

TEST_F(PageTransformDialogTest, PaperSizesKeepTheOrientation) {
    const auto ui = open(1);
    ui.choose("cbTemplate", "A4");
    EXPECT_NEAR(ui.number("spinWidth"), 29.7, 0.01);
    EXPECT_NEAR(ui.number("spinHeight"), 21, 0.01);
    EXPECT_EQ(ui.label("lbSize"), "A4 \u00b7 29.7 \u00d7 21 cm");
    EXPECT_EQ(ui.chosenText("cbRatio"), "A series (1:√2)");
    ui.type("spinWidth", 21);
    EXPECT_NEAR(ui.number("spinHeight"), 14.85, 0.01);
    ui.activate("btPortrait");
    EXPECT_NEAR(ui.number("spinHeight"), 21, 0.01);
    EXPECT_EQ(ui.subtitle("rowTurn"), "Not turned") << "the orientation is the one of the paper only";
    ui.click("btReset");
    EXPECT_NEAR(ui.number("spinWidth"), 400 / POINTS_PER_CM, 0.01);
}

TEST_F(PageTransformDialogTest, TurningSwapsTheSidesAndKeepsTheRest) {
    const auto ui = open(1);
    ui.click("btTurnRight");
    EXPECT_NEAR(ui.number("spinWidth"), 300 / POINTS_PER_CM, 0.01);
    EXPECT_EQ(ui.subtitle("rowTurn"), "90° clockwise");
    EXPECT_FALSE(ui.visible("notes"));
    adw_switch_row_set_active(ADW_SWITCH_ROW(ui.get("swAnnotations")), false);
    EXPECT_TRUE(ui.visible("notes")) << "a stroke at the right of a page that is narrower now";
    apply(ui);
    const auto& change = result->second;
    EXPECT_EQ(change.degreesCW, 90);
    EXPECT_FALSE(change.annotations);
    EXPECT_FALSE(change.size) << "pages of another size only turn";
}

TEST_F(PageTransformDialogTest, OffersOnlyWhatThePagesHave) {
    {
        const auto ui = open(2);  // Neither annotations nor a background to place
        EXPECT_FALSE(ui.visible("swAnnotations"));
        EXPECT_FALSE(ui.visible("contentGroup"));
        ui.choose("cbPages", "All pages (3)");
        EXPECT_TRUE(ui.visible("swAnnotations"));
        EXPECT_TRUE(ui.visible("contentGroup"));
    }
    const auto ui = open(0);
    EXPECT_EQ(ui.chosenText("cbFit"), "Scale to fit") << "the page has a PDF page in it";
    EXPECT_FALSE(ui.visible("rowAnchor"));
    ui.choose("cbFit", "Keep its size");
    EXPECT_TRUE(ui.visible("rowAnchor"));
#ifdef ENABLE_QPDF
    EXPECT_TRUE(ui.sensitive("btOk"));
#else
    EXPECT_FALSE(ui.sensitive("btOk"));
    EXPECT_TRUE(adw_banner_get_revealed(ADW_BANNER(ui.get("bannerNoPdf"))));
#endif
}

TEST_F(PageTransformDialogTest, RangesAndSelections) {
    {
        const auto ui = open(0, {1, 2});
        EXPECT_EQ(ui.chosenText("cbPages"), "Selected pages (2)");
        EXPECT_NEAR(ui.number("spinWidth"), 400 / POINTS_PER_CM, 0.01) << "the size of a selected page";
        ui.type("spinScale", 200);
        EXPECT_NEAR(ui.number("spinWidth"), 800 / POINTS_PER_CM, 0.01);
        apply(ui);
        EXPECT_EQ(result->first, (std::vector<size_t>{1, 2}));
        EXPECT_FALSE(result->second.size);
        EXPECT_NEAR(result->second.factor, 2.0, 1e-9);
        EXPECT_FALSE(ui.visible("swSameSize")) << "they have the same size anyway";
    }
    const auto ui = open(1);
    ui.choose("cbPages", "Some pages…");
    ASSERT_TRUE(ui.visible("txtPages"));
    auto* entry = GTK_EDITABLE(ui.get("txtPages"));
    EXPECT_STREQ(gtk_editable_get_text(entry), "2");
    for (const char* wrong: {"", "x", "7"}) {
        gtk_editable_set_text(entry, wrong);
        EXPECT_FALSE(ui.sensitive("btOk")) << wrong;
        EXPECT_TRUE(gtk_widget_has_css_class(GTK_WIDGET(entry), "error"));
    }
    gtk_editable_set_text(entry, "2-3");
    EXPECT_TRUE(ui.sensitive("btOk"));
    ui.click("btPickPages");
    ToolFixture::pump();
    ui.click("btExportSelectInvert");
    EXPECT_STREQ(gtk_editable_get_text(entry), "1");
    ui.click("btExportSelectAll");
    ui.type("spinWidth", 10);
#ifdef ENABLE_QPDF
    apply(ui);
    EXPECT_EQ(result->first, (std::vector<size_t>{0, 1, 2}));
    ASSERT_TRUE(result->second.size);
    EXPECT_NEAR(result->second.size->width, 10 * POINTS_PER_CM, 0.01);
#endif
}

TEST_F(PageTransformDialogTest, PagesOfSeveralSizes) {
    const auto ui = open(1);
    EXPECT_FALSE(ui.visible("swSameSize"));
    ui.choose("cbPages", "All pages (3)");
    auto* same = ADW_SWITCH_ROW(ui.get("swSameSize"));
    EXPECT_FALSE(adw_switch_row_get_active(same));
    ui.type("spinScale", 50);
    EXPECT_FALSE(adw_switch_row_get_active(same)) << "a scale is for the size each page has";
    ui.type("spinWidth", 20);
    EXPECT_TRUE(adw_switch_row_get_active(same)) << "a size is for all";
    ui.click("btReset");
    EXPECT_FALSE(adw_switch_row_get_active(same));
    ui.type("spinWidth", 20);
    adw_switch_row_set_active(same, false);
    ui.click("btTurnRight");
    EXPECT_FALSE(adw_switch_row_get_active(same)) << "what the user has chosen stays";
#ifdef ENABLE_QPDF
    apply(ui);
    EXPECT_FALSE(result->second.size);
#endif
}

TEST_F(PageTransformDialogTest, ClosingItChangesNothing) {
    const auto ui = open(1);
    ui.choose("cbTemplate", "A4");
    gtk_window_close(ui.window);  // As Escape and Cancel do. The preview may still be rendering.
    ToolFixture::pump();
    EXPECT_FALSE(result);
}

TEST_F(PageTransformDialogTest, TheActionOpensItAndTheResultIsOneStep) {
    auto* control = fixture.control.get();
    control->paperFormat();
    ToolFixture::pump();
    GtkWindow* window = nullptr;
    GListModel* windows = gtk_window_get_toplevels();
    for (guint i = 0; i < g_list_model_get_n_items(windows); ++i) {
        auto* w = GTK_WINDOW(g_list_model_get_item(windows, i));
        if (g_strcmp0(gtk_window_get_title(w), "Resize and Rotate Page") == 0) {
            window = w;
        }
        g_object_unref(w);
    }
    ASSERT_TRUE(window);
    const Widgets ui{window};
    ui.choose("cbPages", "All pages (3)");
    // The page the dialog opened with is A4 already: turning it is no wish to have all pages in its size
    EXPECT_TRUE(ui.visible("swSameSize"));
    EXPECT_FALSE(adw_switch_row_get_active(ADW_SWITCH_ROW(ui.get("swSameSize"))));
    adw_switch_row_set_active(ADW_SWITCH_ROW(ui.get("swSameSize")), true);
    ui.click("btTurnRight");
    const double width = ui.number("spinWidth") * POINTS_PER_CM;
    const double height = ui.number("spinHeight") * POINTS_PER_CM;
#ifdef ENABLE_QPDF
    ui.click("btOk");
    ToolFixture::pump();
    for (size_t i = 0; i < 3; ++i) {
        EXPECT_NEAR(doc().getPage(i)->getWidth(), width, 0.1);
        EXPECT_NEAR(doc().getPage(i)->getHeight(), height, 0.1);
    }
    control->getUndoRedoHandler()->undo();
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
    EXPECT_NEAR(doc().getPage(0)->getWidth(), 595, 0.01);
    EXPECT_NEAR(doc().getPage(2)->getWidth(), 400, 0.01);
#else
    EXPECT_FALSE(ui.sensitive("btOk"));
    gtk_window_close(window);
    ToolFixture::pump();
#endif
}

/// The layout and the sidebar follow every page
TEST_F(PageTransformDialogTest, ManyPagesInAWindow) {
    std::vector<size_t> all{0, 1, 2};
    {
        const auto page = doc().getPage(1);
        xoj::test::editDocument(*fixture.control, [&](const DocumentWrite& write) {
            for (size_t i = 3; i < 500; ++i) {
                doc().addPage(write, std::make_shared<XojPage>(*page));
                all.push_back(i);
            }
        });
        fixture.control->fireDocumentChanged(DOCUMENT_CHANGE_COMPLETE);
        ToolFixture::pump();
    }
    const auto measure = [](auto&& f) {
        const auto start = std::chrono::steady_clock::now();
        f();
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    };
    PageChange change;
    change.size = xoj::PageSize{300, 300};
#ifndef ENABLE_QPDF
    all.erase(all.begin());
#endif
    const double opened = measure([&] { open(1); });
    const double done = measure([&] { fixture.control->getPageController().transformPages(all, change); });
    const double undone = measure([&] { fixture.control->getUndoRedoHandler()->undo(); });
    printf("500 pages in a window: dialog opened in %.2f s, done in %.2f s, undone in %.2f s\n", opened, done, undone);
    // Far above the usual 0.1 s: only to catch work that grows with the square of the number of pages
    if (xoj::test::SPEED_LIMITS) {
        EXPECT_LT(done, 10.0);
        EXPECT_LT(undone, 10.0);
    }
}

TEST_F(PageTransformDialogTest, ThePaperFormatDialogOnlyAsksForASize) {
    std::optional<std::pair<double, double>> size;
    xoj::popup::FormatDialog format(&fixture.paths, fixture.control->getSettings(), 400, 300,
                                    [&](double w, double h) { size.emplace(w, h); });
    gtk_window_present(format.getWindow());
    ToolFixture::pump();
    const Widgets ui{format.getWindow()};
    EXPECT_STREQ(gtk_window_get_title(ui.window), "Paper format");
    ui.choose("cbTemplate", "A4");
    EXPECT_EQ(ui.label("lbPageSummary"), "A4 \u00b7 29.7 \u00d7 21 cm");
    ui.click("btOk");
    ToolFixture::pump();
    ASSERT_TRUE(size);
    EXPECT_NEAR(size->first, 29.7 * POINTS_PER_CM, 0.02);
    EXPECT_NEAR(size->second, 21 * POINTS_PER_CM, 0.01);
}
