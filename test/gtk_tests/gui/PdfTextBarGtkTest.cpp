/*
 * Xournal++
 *
 * The floating bar over selected PDF text, and over a selected highlight
 *
 * @license GNU GPLv2 or later
 */

#include <cstdint>
#include <memory>
#include <shared_mutex>
#include <string>
#include <vector>

#include <cairo-pdf.h>
#include <gdk/gdk.h>

#include "../Onlooker.h"
#include "control/ToolHandler.h"
#include "control/files/DocumentOpener.h"
#include "control/interaction/PageLinks.h"
#include "control/pages/PageController.h"
#include "control/tools/EditSelection.h"
#include "control/tools/PdfElemSelection.h"
#include "control/tools/PdfTextGesture.h"
#include "control/toolstyle/ToolController.h"  // for ToolController
#include "control/zoom/ZoomControl.h"
#include "gui/PageView.h"
#include "gui/PdfFloatingToolbox.h"
#include "gui/XournalView.h"
#include "gui/inputdevices/PositionInputData.h"
#include "model/DocumentWrite.h"
#include "model/LinkTarget.h"
#include "model/Stroke.h"
#include "undo/UndoRedoHandler.h"
#include "view/overlays/PdfElementSelectionView.h"

#include "SidebarGtkFixture.h"

using namespace xoj::sidebar_test;

namespace {

constexpr const char* PRESETS[] = {"pdfTbPresetYellow", "pdfTbPresetGreen",  "pdfTbPresetBlue",
                                   "pdfTbPresetPink",   "pdfTbPresetOrange", "pdfTbPresetPurple"};

class PdfTextBarGtkTest: public SidebarGtkFixture {
protected:
    void SetUp() override {
        SidebarGtkFixture::SetUp();
        if (!window) {
            return;
        }
        ASSERT_NO_FATAL_FAILURE(open(fs::path(GET_TESTFILE(u8"packaged_xopp/pdfBackground/old.xopp.bg.pdf"))));
        // A change of the zoom hides the bar: the window, which is still settling, must not cause one
        control->getZoomControl()->setZoomFitMode(false);
        runMainLoop();
        control->getToolController().selectTool(TOOL_SMART_SELECT);
        window->getXournal()->requestFocus();
    }

    void open(const fs::path& pdf) {
        const auto loaded = std::make_shared<bool>(false);  // for a late callback
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(pdf, false, 0,
                                                                             [loaded](bool ok) { *loaded = ok; });
        ASSERT_TRUE(*loaded);
    }

    /// Lines of text, 30 points from one to the next. The first one is where selectText() starts
    void openLines(int count) {
        const fs::path file = fs::path(g_get_tmp_dir()) / ("xoj-text-bar-" + std::to_string(g_random_int()) + ".pdf");
        cairo_surface_t* pdf = cairo_pdf_surface_create(file.string().c_str(), 595, 842);
        cairo_t* cr = cairo_create(pdf);
        cairo_set_font_size(cr, 12);
        for (int i = 0; i < count; ++i) {
            cairo_move_to(cr, 57, 70 + 30 * i);
            cairo_show_text(cr, "Some words on a line");
        }
        cairo_destroy(cr);
        cairo_surface_destroy(pdf);
        open(file);
        fs::remove(file);
        runMainLoop();
    }

    PdfFloatingToolbox* bar() const { return window->getPdfToolbox(); }
    GtkWidget* get(const char* id) const { return window->get(id); }
    GtkWidget* canvas() const { return window->getXournal()->getWidget(); }
    GtkWidget* focus() const { return gtk_window_get_focus(control->getGtkWindow()); }
    auto elements() const { return control->getCurrentPage()->getSelectedLayer()->getElementsView(); }

    /// The marks on the page: which one, and its color
    std::string marks() const {
        std::shared_lock lock(*control->getDocument());
        std::string all;
        for (const auto* e: elements()) {
            all += std::to_string(static_cast<uint64_t>(e->getElementId())) + ":" +
                   std::to_string(uint32_t(e->getColor())) + " ";
        }
        return all;
    }

    void selectText(double toX = 250, double toY = 80) {
        bar()->newSelection(55, 60, control->getCurrentPage());
        auto* selected = bar()->getSelection();
        selected->currentPos(toX, toY, XojPdfPageSelectionStyle::Linear);
        ASSERT_TRUE(selected->finalizeSelectionAndRepaint(XojPdfPageSelectionStyle::Linear));
        bar()->show(200, 200);
        ASSERT_TRUE(waitFor([this]() { return gtk_widget_get_width(get("pdfTbTextActions")) > 0; }));
    }

    void selectHighlight(Color color) {
        auto stroke = std::make_unique<Stroke>();
        stroke->setToolType(StrokeTool::HIGHLIGHTER);
        stroke->setColor(color);
        stroke->setWidth(12);
        stroke->addPoint(Point(80, 80));
        stroke->addPoint(Point(180, 80));
        const auto* raw = stroke.get();
        auto page = control->getCurrentPage();
        page->getSelectedLayer()->addElement(DocumentWrite(*control->getDocument()), std::move(stroke));
        auto* view = window->getXournal();
        view->setSelection(
                SelectionFactory::createFromElementOnActiveLayer(control.get(), page, view->getViewFor(0), raw)
                        .release());
        bar()->showForObjectSelection(200, 200);
        ASSERT_TRUE(waitFor([this]() { return gtk_widget_get_width(get("pdfTbPalette")) > 0; }));
    }

    /// A key no widget took: it bubbles up to the key controllers of the window
    bool pressUnhandledKey(guint key) {
        gboolean handled = false;
        GListModel* controllers = gtk_widget_observe_controllers(GTK_WIDGET(control->getGtkWindow()));
        for (guint i = 0; !handled && i < g_list_model_get_n_items(controllers); ++i) {
            auto* c = GTK_EVENT_CONTROLLER(g_list_model_get_item(controllers, i));
            if (GTK_IS_EVENT_CONTROLLER_KEY(c) && gtk_event_controller_get_propagation_phase(c) == GTK_PHASE_BUBBLE) {
                g_signal_emit_by_name(c, "key-pressed", key, 0U, GdkModifierType(0), &handled);
            }
            g_object_unref(c);
        }
        g_object_unref(controllers);
        return handled;
    }

    std::vector<std::string> checkedPresets() const {
        std::vector<std::string> res;
        for (const char* id: PRESETS) {
            if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(get(id)))) {
                res.emplace_back(id);
            }
        }
        return res;
    }

    /// The window of the color dialog, once it is on screen
    GtkWindow* colorDialog() const {
        GtkWindow* res = nullptr;
        waitFor([&]() {
            GListModel* windows = gtk_window_get_toplevels();
            for (guint i = 0; i < g_list_model_get_n_items(windows); ++i) {
                auto* w = GTK_WINDOW(g_list_model_get_item(windows, i));
                if (w != control->getGtkWindow() && gtk_widget_get_mapped(GTK_WIDGET(w)) &&
                    gtk_window_get_transient_for(w) == control->getGtkWindow()) {
                    res = w;
                }
                g_object_unref(w);
            }
            return res != nullptr;
        });
        return res;
    }

    /// Answers GTK's color dialog, a (deprecated) GtkDialog, as its buttons do, and waits until it is gone
    void answer(GtkWindow* dialog, int response) {
        ASSERT_NE(g_signal_lookup("response", G_OBJECT_TYPE(dialog)), 0U);
        g_object_add_weak_pointer(G_OBJECT(dialog), reinterpret_cast<gpointer*>(&dialog));
        g_signal_emit_by_name(dialog, "response", response);
        ASSERT_TRUE(waitFor([&]() { return dialog == nullptr; }));
    }
};

TEST_F(PdfTextBarGtkTest, bothRowsStartAndEndAtTheSameEdges) {
    selectText();
    GtkWidget* panel = get("pdfFloatingToolPanel");
    const auto box = [&](const char* id) { return boundsIn(get(id), panel); };
    const auto copy = box("pdfTbCopyText");
    const auto highlight = box("pdfTbHighlight");
    const auto type = box("pdfTbChangeType");
    const auto custom = box("pdfTbHighlightColor");
    EXPECT_FLOAT_EQ(copy.origin.x, highlight.origin.x);
    EXPECT_FLOAT_EQ(copy.size.width, highlight.size.width);
    EXPECT_FLOAT_EQ(type.origin.x + type.size.width, custom.origin.x + custom.size.width);
    EXPECT_FLOAT_EQ(type.size.width, custom.size.width);
    // Swatches are circles
    const auto swatch = box("pdfTbPresetBlue");
    EXPECT_FLOAT_EQ(swatch.size.width, swatch.size.height);
}

TEST_F(PdfTextBarGtkTest, eachColorSitsBesideTheActionsItIsFor) {
    selectText();
    GtkWidget* lines = gtk_widget_get_parent(get("pdfTbTextColor"));
    EXPECT_EQ(gtk_widget_get_parent(get("pdfTbUnderline")), lines);
    EXPECT_EQ(gtk_widget_get_parent(get("pdfTbStrikethrough")), lines);
    EXPECT_EQ(gtk_widget_get_parent(get("pdfTbLink")), lines);
    EXPECT_FALSE(gtk_widget_is_ancestor(get("pdfTbHighlight"), lines));

    EXPECT_EQ(gtk_widget_get_next_sibling(get("pdfTbHighlight")), get("pdfTbPalette"));
    EXPECT_TRUE(gtk_widget_is_ancestor(get("pdfTbHighlightColor"), get("pdfTbPalette")));
}

TEST_F(PdfTextBarGtkTest, thePresetInUseIsTheOnlyOneRinged) {
    auto& highlighter = control->getToolHandler()->getTool(TOOL_HIGHLIGHTER);
    highlighter.setColor(Color(116, 192, 252, 0x80));  // the alpha is no part of the ink
    selectText();
    EXPECT_EQ(checkedPresets(), std::vector<std::string>{"pdfTbPresetBlue"});

    // Clicking the ringed one highlights like any other, and it stays ringed
    g_signal_emit_by_name(get("pdfTbPresetBlue"), "clicked");
    EXPECT_FALSE(bar()->hasSelection());
    EXPECT_TRUE(bar()->isHidden());
    ASSERT_GT(elements().size(), 0U);
    EXPECT_EQ(elements().front()->getColor(), Color(116, 192, 252));
    EXPECT_EQ(checkedPresets(), std::vector<std::string>{"pdfTbPresetBlue"});

    highlighter.setColor(Color(1, 2, 3));
    selectText();
    EXPECT_TRUE(checkedPresets().empty());
}

TEST_F(PdfTextBarGtkTest, aSelectedHighlightOffersColorsOnly) {
    selectText();
    EXPECT_TRUE(gtk_widget_get_mapped(get("pdfTbHighlight")));
    bar()->userCancelSelection();

    selectHighlight(Color(140, 233, 154));
    EXPECT_FALSE(bar()->isHidden());
    for (const char* id: {"pdfTbCopyText", "pdfTbHighlight", "pdfTbUnderline", "pdfTbStrikethrough", "pdfTbLink",
                          "pdfTbTextColor", "pdfTbChangeType"}) {
        EXPECT_FALSE(gtk_widget_get_mapped(get(id))) << id;
    }
    EXPECT_TRUE(gtk_widget_get_mapped(get("pdfTbHighlightColor")));
    EXPECT_EQ(checkedPresets(), std::vector<std::string>{"pdfTbPresetGreen"});

    g_signal_emit_by_name(get("pdfTbPresetPink"), "clicked");
    EXPECT_TRUE(bar()->isHidden());
    control->clearSelection();
    ASSERT_EQ(elements().size(), 1U);
    EXPECT_EQ(elements().front()->getColor(), Color(250, 162, 193));

    // The text actions are back for the next text selection
    selectText();
    EXPECT_TRUE(gtk_widget_get_mapped(get("pdfTbHighlight")));
    EXPECT_TRUE(gtk_widget_get_mapped(get("pdfTbUnderline")));
}

TEST_F(PdfTextBarGtkTest, theTextColorMarksNothingUntilALineIsDrawn) {
    selectText();
    bar()->pickTextColor(Color(200, 0, 0));
    EXPECT_TRUE(bar()->hasSelection());
    EXPECT_FALSE(bar()->isHidden());
    EXPECT_EQ(elements().size(), 0U);

    g_signal_emit_by_name(get("pdfTbUnderline"), "clicked");
    ASSERT_GT(elements().size(), 0U);
    EXPECT_EQ(elements().front()->getColor(), Color(200, 0, 0));
}

TEST_F(PdfTextBarGtkTest, everyButtonHasATooltipAndLeavesTheKeyboardOnTheCanvas) {
    selectText();
    std::vector<const char*> ids{"pdfTbCopyText", "pdfTbHighlight", "pdfTbUnderline",  "pdfTbStrikethrough",
                                 "pdfTbLink",     "pdfTbTextColor", "pdfTbChangeType", "pdfTbHighlightColor"};
    ids.insert(ids.end(), std::begin(PRESETS), std::end(PRESETS));
    for (const char* id: ids) {
        const char* tooltip = gtk_widget_get_tooltip_text(get(id));
        EXPECT_TRUE(tooltip && *tooltip) << id;
        EXPECT_FALSE(gtk_widget_get_focus_on_click(get(id))) << id;
        EXPECT_TRUE(gtk_widget_get_focusable(get(id))) << id;
    }
}

TEST_F(PdfTextBarGtkTest, theCustomColorIsAppliedByTheDialogAndCancellingKeepsTheSelection) {
    selectText();
    g_signal_emit_by_name(get("pdfTbHighlightColor"), "clicked");
    GtkWindow* dialog = colorDialog();
    ASSERT_NE(dialog, nullptr);
    answer(dialog, GTK_RESPONSE_CANCEL);
    EXPECT_TRUE(bar()->hasSelection());
    EXPECT_FALSE(bar()->isHidden());
    EXPECT_EQ(elements().size(), 0U);

    // Taking the color the dialog starts with counts as a pick
    control->getToolHandler()->getTool(TOOL_HIGHLIGHTER).setColor(Color(116, 192, 252));
    bar()->show(200, 200);
    g_signal_emit_by_name(get("pdfTbHighlightColor"), "clicked");
    dialog = colorDialog();
    ASSERT_NE(dialog, nullptr);
    answer(dialog, GTK_RESPONSE_OK);
    ASSERT_TRUE(waitFor([this]() { return elements().size() > 0; }));
    EXPECT_EQ(elements().front()->getColor(), Color(116, 192, 252));
    EXPECT_FALSE(bar()->hasSelection());
}

TEST_F(PdfTextBarGtkTest, closingTheWindowWithTheColorDialogOpenIsSafe) {
    selectText();
    g_signal_emit_by_name(get("pdfTbTextColor"), "clicked");
    ASSERT_NE(colorDialog(), nullptr);
    // TearDown destroys the window; the dialog's answer comes after that
}

TEST_F(PdfTextBarGtkTest, escapeOnAButtonOfTheBarCancelsTheSelection) {
    selectText();
    ASSERT_TRUE(gtk_widget_grab_focus(get("pdfTbUnderline")));
    ASSERT_EQ(focus(), get("pdfTbUnderline"));
    EXPECT_TRUE(pressUnhandledKey(GDK_KEY_Escape));
    EXPECT_FALSE(bar()->hasSelection());
    EXPECT_TRUE(bar()->isHidden());
    EXPECT_EQ(focus(), canvas());

    selectHighlight(Color(140, 233, 154));
    ASSERT_TRUE(gtk_widget_grab_focus(get("pdfTbPresetPink")));
    EXPECT_TRUE(pressUnhandledKey(GDK_KEY_Escape));
    EXPECT_EQ(window->getXournal()->getSelection(), nullptr);
    EXPECT_TRUE(bar()->isHidden());
    EXPECT_EQ(focus(), canvas());
}

TEST_F(PdfTextBarGtkTest, toolKeysWorkWhileTheBarHasTheKeyboard) {
    selectText();
    ASSERT_TRUE(gtk_widget_grab_focus(get("pdfTbUnderline")));
    EXPECT_TRUE(pressUnhandledKey(GDK_KEY_p));
    EXPECT_EQ(control->getToolHandler()->getToolType(), TOOL_PEN);
    EXPECT_EQ(focus(), canvas());
}

}  // namespace

namespace {
GtkWidget* findNamed(GtkWidget* root, const std::string& name) {
    if (name == gtk_widget_get_name(root)) {
        return root;
    }
    for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
        if (GtkWidget* found = findNamed(c, name)) {
            return found;
        }
    }
    return nullptr;
}

/// The canvas composes only the part of the page under the selection again, also before anything is selected
TEST_F(PdfTextBarGtkTest, theSelectionOfPdfTextSaysWhereItIs) {
    ASSERT_NO_FATAL_FAILURE(openLines(20));
    auto* page = window->getXournal()->getViewFor(0);
    page->addOverlayView(std::make_unique<xoj::view::PdfElementSelectionView>(
            bar()->newSelection(55, 60, control->getCurrentPage()), page, Color(0xff0000U)));
    auto* selection = bar()->getSelection();
    const Range empty = page->getOverlayBoundsInLayout({0, 0}, 2.0);
    EXPECT_LE(empty.getWidth(), 16);
    EXPECT_LE(empty.getHeight(), 16);

    selection->currentPos(250, 80, XojPdfPageSelectionStyle::Linear);
    ASSERT_TRUE(selection->finalizeSelectionAndRepaint(XojPdfPageSelectionStyle::Linear));
    const Range region = selection->getRegionBbox();
    ASSERT_GT(region.getWidth(), 0);
    const Range area = page->getOverlayBoundsInLayout({0, 0}, 2.0);
    EXPECT_LE(area.minX, 2 * region.minX);
    EXPECT_LE(area.minY, 2 * region.minY);
    EXPECT_GE(area.maxX, 2 * region.maxX);
    EXPECT_GE(area.maxY, 2 * region.maxY);
    EXPECT_LE(area.getWidth(), 2 * region.getWidth() + 16);
    EXPECT_LE(area.getHeight(), 2 * region.getHeight() + 16);
}

}  // namespace

TEST_F(PdfTextBarGtkTest, theLinkIsAnUnderlineMadeInOneStep) {
    const auto popover = [&](const char* name) { return findNamed(window->getXournal()->getWidget(), name); };
    selectText();
    g_signal_emit_by_name(get("pdfTbLink"), "clicked");
    ASSERT_TRUE(waitFor([&]() { return popover("linkEditor") && gtk_widget_get_mapped(popover("linkEditor")); }));
    EXPECT_FALSE(gtk_widget_get_visible(popover("linkEditorRemove")));

    // Closing it changes nothing
    gtk_popover_popdown(GTK_POPOVER(popover("linkEditor")));
    ASSERT_TRUE(waitFor([&]() { return !gtk_widget_get_mapped(popover("linkEditor")); }));
    EXPECT_TRUE(bar()->hasSelection());
    EXPECT_FALSE(bar()->isHidden());
    EXPECT_EQ(elements().size(), 0U);

    g_signal_emit_by_name(get("pdfTbLink"), "clicked");
    ASSERT_TRUE(waitFor([&]() { return gtk_widget_get_mapped(popover("linkEditor")); }));
    gtk_editable_set_text(GTK_EDITABLE(popover("linkEditorAddress")), "example.org");
    g_signal_emit_by_name(popover("linkEditorAddress"), "activate");
    EXPECT_FALSE(bar()->hasSelection());
    EXPECT_TRUE(bar()->isHidden());
    ASSERT_GT(elements().size(), 0U);
    for (const auto* e: elements()) {
        ASSERT_NE(e->getLink(), nullptr);
        EXPECT_EQ(e->getLink()->toClipboardText(), "url:https://example.org");
        EXPECT_EQ(static_cast<const Stroke*>(e)->getWidth(), 1);
    }

    // The words are what is clicked, not only the thin line below them
    const auto* line = static_cast<const Stroke*>(elements().front());
    const auto start = line->getPointVector().front();
    xoj::interaction::PageLinks links;
    const auto page = control->getCurrentPage();
    const auto at = [&](double dx, double dy) {
        return links.at(*control->getDocument(), page, start.x + dx, start.y + dy, 1.0).has_value();
    };
    EXPECT_TRUE(at(5, 0));
    EXPECT_TRUE(at(5, -10));
    EXPECT_FALSE(at(5, -40));
    EXPECT_FALSE(at(-20, -10));

    control->getUndoRedoHandler()->undo();
    EXPECT_EQ(elements().size(), 0U);
    links.elementsChanged();
    EXPECT_FALSE(at(5, -10));
}

TEST_F(PdfTextBarGtkTest, highlightingMoreInAnotherColorIsOneStepWithTheRecoloredMarks) {
    auto* history = control->getUndoRedoHandler();
    ASSERT_NO_FATAL_FAILURE(openLines(3));
    selectText(400, 98);
    bar()->pickHighlightColor(Color(1, 2, 3));
    const std::string first = marks();
    const size_t firstCount = elements().size();
    ASSERT_EQ(firstCount, 2U) << "one for each line";
    EXPECT_EQ(history->undoDescription(), "Undo: Draw stroke");

    selectText(400, 128);
    std::vector<ElementId> ids;
    for (const auto* e: elements()) {
        ids.push_back(e->getElementId());
    }
    std::string second;
    {
        xoj::test::Onlooker onlooker(*control, [this] { return marks(); });
        bar()->pickHighlightColor(Color(4, 5, 6));
        second = marks();
        ASSERT_FALSE(onlooker.seen.empty());
        for (const std::string& seen: onlooker.seen) {
            EXPECT_EQ(seen, second);
        }
    }
    ASSERT_EQ(elements().size(), 3U) << "a new mark";
    size_t recolored = 0;
    for (size_t i = 0; i < firstCount; ++i) {
        EXPECT_EQ(elements()[i]->getElementId(), ids[i]);
        recolored += elements()[i]->getColor() == Color(4, 5, 6) ? 1 : 0;
    }
    EXPECT_EQ(recolored, 2U);
    EXPECT_EQ(history->undoDescription(), "Undo: Change color");

    xoj::test::Onlooker onlooker(*control, [this] { return marks(); });
    history->undo();
    EXPECT_EQ(marks(), first);
    ASSERT_FALSE(onlooker.seen.empty());
    for (const std::string& seen: onlooker.seen) {
        EXPECT_EQ(seen, first);
    }
    onlooker.seen.clear();
    history->redo();
    EXPECT_EQ(marks(), second);
    ASSERT_FALSE(onlooker.seen.empty());
    for (const std::string& seen: onlooker.seen) {
        EXPECT_EQ(seen, second);
    }
    history->undo();
    history->undo();
    EXPECT_EQ(marks(), "");
    EXPECT_FALSE(history->canUndo());
    history->redo();
    history->redo();
    EXPECT_EQ(marks(), second);
}

TEST_F(PdfTextBarGtkTest, highlightingAgainInTheSameColorMakesNoStep) {
    auto* history = control->getUndoRedoHandler();
    selectText();
    bar()->pickHighlightColor(Color(1, 2, 3));
    const std::string first = marks();
    history->undo();
    history->redo();
    selectText();
    bar()->pickHighlightColor(Color(1, 2, 3));
    EXPECT_EQ(marks(), first);
    history->undo();
    EXPECT_EQ(marks(), "");
    EXPECT_FALSE(history->canUndo());
}

TEST_F(PdfTextBarGtkTest, underlineAndStrikeFollowTextDirectionOnRotatedPage) {
    const double origW = control->getCurrentPage()->getWidth();
    const double origH = control->getCurrentPage()->getHeight();

    auto selectBox = [&](double x1, double y1, double x2, double y2) -> std::vector<XojPdfRectangle> {
        bar()->newSelection(x1, y1, control->getCurrentPage());
        auto* selected = bar()->getSelection();
        selected->currentPos(x2, y2, XojPdfPageSelectionStyle::Linear);
        EXPECT_TRUE(selected->finalizeSelectionAndRepaint(XojPdfPageSelectionStyle::Linear));
        EXPECT_FALSE(selected->getSelectedText().empty());
        const auto rects = selected->getSelectedTextRects();
        bar()->show(200, 200);
        EXPECT_TRUE(waitFor([this]() { return gtk_widget_get_width(get("pdfTbTextActions")) > 0; }));
        return rects;
    };

    // Baseline on unrotated page (0°): a single line at x=[55..250], y=[60..80]
    const auto unrotatedRects = selectBox(55, 60, 250, 80);
    ASSERT_GT(unrotatedRects.size(), 0U);
    bar()->userCancelSelection();

    // Rotate 90° CW: horizontal text at [55..250]x[60..80] becomes vertical top-to-bottom at
    // x'=[origH-80..origH-60], y'=[55..250].
    control->getPageController().rotatePages({0}, 90);
    runMainLoop();
    {
        const auto rects = selectBox(origH - 80, 55, origH - 60, 250);
        ASSERT_GT(rects.size(), 0U);
        ASSERT_LE(rects.size(), 4U);  // merged by line (or word if Poppler's selection region omits spaces)

        // Underline at 90° CW: vertical along the left (baseline) edge of each line
        g_signal_emit_by_name(get("pdfTbUnderline"), "clicked");
        ASSERT_EQ(elements().size(), rects.size());
        for (size_t i = 0; i < rects.size(); ++i) {
            const double left = std::min(rects[i].x1, rects[i].x2);
            const auto* u = dynamic_cast<const Stroke*>(elements()[i]);
            ASSERT_NE(u, nullptr);
            ASSERT_EQ(u->getPointCount(), 2U);
            EXPECT_NEAR(u->getPointVector()[0].x, left, 1e-6);
            EXPECT_NEAR(u->getPointVector()[1].x, left, 1e-6);
            EXPECT_NEAR(std::abs(u->getPointVector()[1].y - u->getPointVector()[0].y),
                        std::abs(rects[i].y2 - rects[i].y1), 1e-6);
        }
        control->getUndoRedoHandler()->undo();

        // Strike at 90° CW: vertical through the horizontal center
        selectBox(origH - 80, 55, origH - 60, 250);
        g_signal_emit_by_name(get("pdfTbStrikethrough"), "clicked");
        ASSERT_EQ(elements().size(), rects.size());
        for (size_t i = 0; i < rects.size(); ++i) {
            const double midX = (rects[i].x1 + rects[i].x2) / 2;
            const auto* st = dynamic_cast<const Stroke*>(elements()[i]);
            ASSERT_NE(st, nullptr);
            EXPECT_NEAR(st->getPointVector()[0].x, midX, 1e-6);
            EXPECT_NEAR(st->getPointVector()[1].x, midX, 1e-6);
        }
        control->getUndoRedoHandler()->undo();

        // Highlight at 90° CW: vertical strokes, recolored in place without duplication
        selectBox(origH - 80, 55, origH - 60, 250);
        g_signal_emit_by_name(get("pdfTbPresetYellow"), "clicked");
        ASSERT_EQ(elements().size(), rects.size());
        selectBox(origH - 80, 55, origH - 60, 250);
        g_signal_emit_by_name(get("pdfTbPresetBlue"), "clicked");
        ASSERT_EQ(elements().size(), rects.size());
        for (const auto* e: elements()) {
            EXPECT_EQ(e->getColor(), Color(116, 192, 252));
        }
        control->getUndoRedoHandler()->undo();
        control->getUndoRedoHandler()->undo();
        ASSERT_EQ(elements().size(), 0U);
    }

    // Rotate another 90° CW -> 180° total: upside-down horizontal text, baseline at top (minY)
    control->getPageController().rotatePages({0}, 90);
    runMainLoop();
    {
        const auto rects = selectBox(origW - 250, origH - 80, origW - 55, origH - 60);
        ASSERT_GT(rects.size(), 0U);

        g_signal_emit_by_name(get("pdfTbUnderline"), "clicked");
        ASSERT_EQ(elements().size(), rects.size());
        for (size_t i = 0; i < rects.size(); ++i) {
            const double top = std::min(rects[i].y1, rects[i].y2);
            const auto* u = dynamic_cast<const Stroke*>(elements()[i]);
            ASSERT_NE(u, nullptr);
            EXPECT_NEAR(u->getPointVector()[0].y, top, 1e-6);
            EXPECT_NEAR(u->getPointVector()[1].y, top, 1e-6);
            EXPECT_GT(std::abs(u->getPointVector()[1].x - u->getPointVector()[0].x), 10.0);
        }
        control->getUndoRedoHandler()->undo();

        selectBox(origW - 250, origH - 80, origW - 55, origH - 60);
        g_signal_emit_by_name(get("pdfTbStrikethrough"), "clicked");
        ASSERT_EQ(elements().size(), rects.size());
        for (size_t i = 0; i < rects.size(); ++i) {
            const double midY = (rects[i].y1 + rects[i].y2) / 2;
            const auto* st = dynamic_cast<const Stroke*>(elements()[i]);
            ASSERT_NE(st, nullptr);
            EXPECT_NEAR(st->getPointVector()[0].y, midY, 1e-6);
            EXPECT_NEAR(st->getPointVector()[1].y, midY, 1e-6);
        }
        control->getUndoRedoHandler()->undo();
    }

    // Rotate another 90° CW -> 270° total: vertical bottom-to-top text, baseline at right (maxX)
    control->getPageController().rotatePages({0}, 90);
    runMainLoop();
    {
        const auto rects = selectBox(60, origW - 250, 80, origW - 55);
        ASSERT_GT(rects.size(), 0U);
        ASSERT_LE(rects.size(), 4U);

        g_signal_emit_by_name(get("pdfTbUnderline"), "clicked");
        ASSERT_EQ(elements().size(), rects.size());
        for (size_t i = 0; i < rects.size(); ++i) {
            const double right = std::max(rects[i].x1, rects[i].x2);
            const auto* u = dynamic_cast<const Stroke*>(elements()[i]);
            ASSERT_NE(u, nullptr);
            EXPECT_NEAR(u->getPointVector()[0].x, right, 1e-6);
            EXPECT_NEAR(u->getPointVector()[1].x, right, 1e-6);
            EXPECT_GT(std::abs(u->getPointVector()[1].y - u->getPointVector()[0].y), 10.0);
        }
        control->getUndoRedoHandler()->undo();

        selectBox(60, origW - 250, 80, origW - 55);
        g_signal_emit_by_name(get("pdfTbStrikethrough"), "clicked");
        ASSERT_EQ(elements().size(), rects.size());
        for (size_t i = 0; i < rects.size(); ++i) {
            const double midX = (rects[i].x1 + rects[i].x2) / 2;
            const auto* st = dynamic_cast<const Stroke*>(elements()[i]);
            ASSERT_NE(st, nullptr);
            EXPECT_NEAR(st->getPointVector()[0].x, midX, 1e-6);
            EXPECT_NEAR(st->getPointVector()[1].x, midX, 1e-6);
        }
        control->getUndoRedoHandler()->undo();
    }
}

TEST_F(PdfTextBarGtkTest, aPageWhosePdfPageIsMissingStartsNoTextSelection) {
    // As after opening a document whose PDF file is gone or shorter: the page names a PDF page which is not there
    auto page = control->getCurrentPage();
    page->setBackgroundPdfPageNr(DocumentWrite(*control->getDocument()), 99);
    ASSERT_EQ(control->getDocument()->getPdfPage(99), nullptr);
    auto* view = window->getXournal()->getViewFor(0);
    const double zoom = control->getZoomControl()->getZoom();
    const auto at = [zoom](double x, double y, GdkModifierType state) {
        PositionInputData p{};
        p.x = x * zoom;
        p.y = y * zoom;
        p.pressure = Point::NO_PRESSURE;
        p.state = state;
        return p;
    };

    // Smart select's Alt+drag, which takes PDF text also where there is none under the press
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    view->onButtonPressEvent(at(55, 60, GDK_ALT_MASK));
    view->onMotionNotifyEvent(at(250, 80, GDK_ALT_MASK));
    view->onButtonReleaseEvent(at(250, 80, GDK_ALT_MASK));
    EXPECT_FALSE(bar()->hasSelection());

    control->getToolController().selectTool(TOOL_SELECT_PDF_TEXT_LINEAR);
    view->onButtonPressEvent(at(55, 60, GdkModifierType(0)));
    view->onMotionNotifyEvent(at(250, 80, GdkModifierType(0)));
    view->onButtonReleaseEvent(at(250, 80, GdkModifierType(0)));
    EXPECT_FALSE(bar()->hasSelection());
}

TEST_F(PdfTextBarGtkTest, theSelectionIsOfThePageWhichWasPressedNotOfTheCurrentOne) {
    ASSERT_NO_FATAL_FAILURE(openLines(1));
    control->getPageController().duplicatePages({0});
    runMainLoop();
    const auto second = control->getDocument()->getPage(1);
    second->setBackgroundPdfPageNr(DocumentWrite(*control->getDocument()), 99);
    control->firePageSelected(second);
    ASSERT_EQ(control->getCurrentPage(), second);

    PdfTextGesture gesture(control.get(), control->getDocument()->getPage(0), *window->getXournal()->getViewFor(0),
                           XojPdfPageSelectionStyle::Linear);
    PositionInputData p{};
    p.x = 55;
    p.y = 66;
    gesture.onButtonPressEvent(p, 1.0);
    ASSERT_TRUE(bar()->hasSelection());
    EXPECT_EQ(bar()->getSelection()->getSelectionPageNr(), 0U);
    p.x = 250;
    gesture.onButtonReleaseEvent(p, 1.0);
}
