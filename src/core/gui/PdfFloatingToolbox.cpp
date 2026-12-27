#include "PdfFloatingToolbox.h"

#include <algorithm>  // for max, min
#include <array>
#include <cmath>    // for abs
#include <cstddef>  // for size_t
#include <memory>
#include <string>       // for string
#include <tuple>        // for tuple_size
#include <type_traits>  // for decay_t
#include <utility>      // for move
#include <vector>       // for vector

#include <glib-object.h>  // for G_CALLBACK, g_signal_connect
#include <graphene.h>     // for graphene_point_t
#include <gtk/gtk.h>

#include "control/Control.h"      // for Control
#include "control/ToolEnums.h"    // for ToolType, TOOL_SELECT_PDF_TEXT_LI...
#include "control/ToolHandler.h"  // for ToolHandler
#include "control/tools/EditSelection.h"
#include "control/tools/PdfElemSelection.h"
#include "control/toolstyle/ToolController.h"   // for ToolController
#include "gui/PageView.h"                       // for XojPageView
#include "gui/XournalView.h"                    // for XournalView
#include "gui/toolbarMenubar/icon/ColorIcon.h"  // for newGtkImage
#include "model/Document.h"                     // for Document
#include "model/HighlightPresets.h"             // for presets
#include "model/Layer.h"                        // for Layer
#include "model/PageRef.h"                      // for PageRef
#include "model/Point.h"                        // for Point
#include "model/Stroke.h"                       // for Stroke, BUTT, StrokeTool::HIGHLIG...
#include "model/XojPage.h"                      // for XojPage
#include "undo/ColorUndoAction.h"               // for ColorUndoAction
#include "undo/EditRecorder.h"                  // for EditRecorder
#include "undo/GroupUndoAction.h"               // for GroupUndoAction
#include "undo/UndoAction.h"                    // for UndoAction
#include "undo/UndoRedoHandler.h"               // for UndoRedoHandler
#include "util/Assert.h"                        // for xoj_assert
#include "util/GtkUtil.h"                       // for setAccessibleLabel
#include "util/i18n.h"
#include "util/raii/GLibGuards.h"  // for GErrorGuard
#include "util/safe_casts.h"       // for round_cast

#include "MainWindow.h"  // for MainWindow

namespace {

constexpr double PDF_HIGHLIGHT_MATCH_TOLERANCE = 1.0;

/// The buttons in main.ui, in the order of xoj::highlight::presets()
constexpr std::array PRESET_BUTTONS{"pdfTbPresetYellow", "pdfTbPresetGreen",  "pdfTbPresetBlue",
                                    "pdfTbPresetPink",   "pdfTbPresetOrange", "pdfTbPresetPurple"};
static_assert(PRESET_BUTTONS.size() == std::tuple_size_v<std::decay_t<decltype(xoj::highlight::presets())>>);

/// Icon sizes of the palette strip (ColorToolItem, ColorSelectorToolItem)
constexpr int SWATCH_SIZE = 18;
constexpr int PICKER_SIZE = 22;
/// Between the small icons of underline and strikethrough
constexpr int LINE_PICKER_SIZE = 20;

/// The ink a color shows: the alpha of a tool's color is not part of it
Color opaque(Color c) {
    c.alpha = 0xff;
    return c;
}

bool approximatelyEqual(double lhs, double rhs) { return std::abs(lhs - rhs) <= PDF_HIGHLIGHT_MATCH_TOLERANCE; }

bool isPdfHighlightForRect(const Stroke& stroke, const XojPdfRectangle& rect) {
    if (stroke.getToolType() != StrokeTool::HIGHLIGHTER || stroke.getStrokeCapStyle() != StrokeCapStyle::BUTT ||
        stroke.getPointCount() != 2) {
        return false;
    }

    const auto& points = stroke.getPointVector();
    if (points[0].z != Point::NO_PRESSURE || points[1].z != Point::NO_PRESSURE) {
        return false;
    }

    const double rectLeft = std::min(rect.x1, rect.x2);
    const double rectRight = std::max(rect.x1, rect.x2);
    const double rectTop = std::min(rect.y1, rect.y2);
    const double rectBottom = std::max(rect.y1, rect.y2);
    const double rectMiddleY = (rectTop + rectBottom) / 2;
    const double rectMiddleX = (rectLeft + rectRight) / 2;
    const double rectHeight = rectBottom - rectTop;
    const double rectWidth = rectRight - rectLeft;

    const double lineLeft = std::min(points[0].x, points[1].x);
    const double lineRight = std::max(points[0].x, points[1].x);
    const double lineTop = std::min(points[0].y, points[1].y);
    const double lineBottom = std::max(points[0].y, points[1].y);

    const bool matchesHorizontal = approximatelyEqual(points[0].y, points[1].y) &&
                                   approximatelyEqual(lineLeft, rectLeft) && approximatelyEqual(lineRight, rectRight) &&
                                   approximatelyEqual((lineTop + lineBottom) / 2, rectMiddleY) &&
                                   approximatelyEqual(stroke.getWidth(), rectHeight);
    const bool matchesVertical = approximatelyEqual(points[0].x, points[1].x) && approximatelyEqual(lineTop, rectTop) &&
                                 approximatelyEqual(lineBottom, rectBottom) &&
                                 approximatelyEqual((lineLeft + lineRight) / 2, rectMiddleX) &&
                                 approximatelyEqual(stroke.getWidth(), rectWidth);
    return matchesHorizontal || matchesVertical;
}

}  // namespace

PdfFloatingToolbox::PdfFloatingToolbox(MainWindow* theMainWindow, GtkOverlay* overlay):
        theMainWindow(theMainWindow), overlay(overlay, xoj::util::ref), position({0, 0}) {
    this->floatingToolbox = theMainWindow->get("pdfFloatingToolbox");

    gtk_overlay_add_overlay(overlay, this->floatingToolbox);

    connectSignal(overlay, "get-child-position", G_CALLBACK(this->getOverlayPosition));

    connectSignal(theMainWindow->get("pdfTbHighlight"), "clicked", G_CALLBACK(this->highlightCb));
    connectSignal(theMainWindow->get("pdfTbCopyText"), "clicked", G_CALLBACK(this->copyTextCb));
    connectSignal(theMainWindow->get("pdfTbUnderline"), "clicked", G_CALLBACK(this->underlineCb));
    connectSignal(theMainWindow->get("pdfTbStrikethrough"), "clicked", G_CALLBACK(this->strikethroughCb));
    connectSignal(theMainWindow->get("pdfTbLink"), "clicked", G_CALLBACK(this->linkCb));
    connectSignal(theMainWindow->get("pdfTbChangeType"), "clicked", G_CALLBACK(this->switchSelectTypeCb));

    connectSignal(theMainWindow->get("pdfTbHighlightColor"), "clicked", G_CALLBACK(highlightColorCb));
    connectSignal(theMainWindow->get("pdfTbTextColor"), "clicked", G_CALLBACK(textColorCb));

    gtk_widget_set_tooltip_text(theMainWindow->get("pdfTbCopyText"),
                                (std::string(_("Copy selected text")) + " (Ctrl+C)").c_str());
    for (const auto* name: {"pdfTbCopyText", "pdfTbHighlight", "pdfTbUnderline", "pdfTbStrikethrough", "pdfTbLink",
                            "pdfTbTextColor", "pdfTbChangeType", "pdfTbHighlightColor"}) {
        auto* widget = theMainWindow->get(name);
        xoj::util::gtk::setAccessibleLabel(widget, gtk_widget_get_tooltip_text(widget));
    }
    for (size_t i = 0; i < PRESET_BUTTONS.size(); ++i) {
        const auto& preset = xoj::highlight::presets()[i];
        auto* button = theMainWindow->get(PRESET_BUTTONS[i]);
        gtk_button_set_child(GTK_BUTTON(button), ColorIcon::newGtkImage(preset.color, SWATCH_SIZE));
        gtk_widget_set_tooltip_text(button, _(preset.label));
        xoj::util::gtk::setAccessibleLabel(button, _(preset.label));
        g_object_set_data(G_OBJECT(button), "pdf-highlight-preset", GINT_TO_POINTER(int(i)));
        connectSignal(button, "clicked", G_CALLBACK(highlightPresetCb));
    }
    this->clearSelection();
    this->hide();
}

void PdfFloatingToolbox::connectSignal(gpointer instance, const char* detailedSignal, GCallback handler) {
    if (!instance) {
        return;
    }
    const gulong id = g_signal_connect(instance, detailedSignal, handler, this);
    signalConnections.emplace_back(xoj::util::GObjectSPtr<GObject>(G_OBJECT(instance), xoj::util::ref), id);
}

PdfFloatingToolbox::~PdfFloatingToolbox() {
    alive.invalidate();
    g_cancellable_cancel(colorDialogCancellable.get());
    for (const auto& [obj, id]: signalConnections) {
        if (obj && id != 0 && g_signal_handler_is_connected(obj.get(), id)) {
            g_signal_handler_disconnect(obj.get(), id);
        }
    }
    signalConnections.clear();
}

PdfElemSelection* PdfFloatingToolbox::getSelection() const { return this->pdfElemSelection.get(); }
bool PdfFloatingToolbox::hasSelection() const { return this->getSelection() != nullptr; }

void PdfFloatingToolbox::clearSelection() { this->pdfElemSelection.reset(); }

auto PdfFloatingToolbox::newSelection(double x, double y) -> const PdfElemSelection* {
    this->pdfElemSelection = std::make_unique<PdfElemSelection>(x, y, this->theMainWindow->getControl());
    return this->pdfElemSelection.get();
}

void PdfFloatingToolbox::show(int x, int y) {
    xoj_assert(this->getSelection());
    this->objectSelection = false;
    this->position = {x, y};

    // Use the persistent color of the regular Highlighter tool. PDF text selection tools have their own transient
    // marker color, which should not override the user's selected highlighter color.
    auto* toolHandler = theMainWindow->getXournal()->getControl()->getToolHandler();
    this->color = toolHandler->getTool(TOOL_HIGHLIGHTER).getColor();
    const auto& textTool = toolHandler->getTool(TOOL_TEXT);
    this->textColor =
            textTool.hasCapability(TOOL_CAP_COLOR) ? textTool.getColor() : toolHandler->getTool(TOOL_PEN).getColor();
    updateColorButtons();
    this->show();
}

void PdfFloatingToolbox::updateColorButtons() {
    const auto showInPicker = [this](const char* name, Color c, int size) {
        gtk_button_set_child(GTK_BUTTON(theMainWindow->get(name)),
                             ColorIcon::newGtkImage(opaque(c), size, ColorIcon::Style::PICKER));
    };
    showInPicker("pdfTbHighlightColor", this->color, PICKER_SIZE);
    showInPicker("pdfTbTextColor", this->textColor, LINE_PICKER_SIZE);
    for (size_t i = 0; i < PRESET_BUTTONS.size(); ++i) {
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(theMainWindow->get(PRESET_BUTTONS[i])),
                                     opaque(this->color) == xoj::highlight::presets()[i].color);
    }
}

void PdfFloatingToolbox::highlightPresetCb(GtkButton* button, PdfFloatingToolbox* pft) {
    const auto index = size_t(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "pdf-highlight-preset")));
    xoj_assert(index < PRESET_BUTTONS.size());
    pft->pickHighlightColor(xoj::highlight::presets()[index].color);
}

void PdfFloatingToolbox::showForObjectSelection(int x, int y) {
    auto* selection = theMainWindow->getXournal()->getSelection();
    if (!selection) {
        return;
    }
    bool found = false;
    for (const auto* element: selection->getElementsView()) {
        const auto* stroke = dynamic_cast<const Stroke*>(element);
        if (!stroke || stroke->getToolType() != StrokeTool::HIGHLIGHTER) {
            return;
        }
        this->color = stroke->getColor();
        found = true;
    }
    if (!found) {
        return;
    }
    this->objectSelection = true;
    this->position = {x, y};
    updateColorButtons();
    this->show();
}

void PdfFloatingToolbox::chooseColor(const char* title, Color initial, void (PdfFloatingToolbox::*picked)(Color)) {
    xoj::util::GObjectSPtr<GtkColorDialog> dialog(gtk_color_dialog_new(), xoj::util::adopt);
    gtk_color_dialog_set_title(dialog.get(), title);
    gtk_color_dialog_set_with_alpha(dialog.get(), false);

    struct DialogState {
        xoj::util::AliveToken alive;
        PdfFloatingToolbox* self;
        void (PdfFloatingToolbox::*picked)(Color);
    };

    g_cancellable_cancel(colorDialogCancellable.get());
    colorDialogCancellable.reset(g_cancellable_new(), xoj::util::adopt);

    const GdkRGBA rgba = Util::rgb_to_GdkRGBA(opaque(initial));
    gtk_color_dialog_choose_rgba(
            dialog.get(), GTK_WINDOW(theMainWindow->getWindow()), &rgba, colorDialogCancellable.get(),
            +[](GObject* source, GAsyncResult* res, gpointer data) {
                std::unique_ptr<DialogState> state(static_cast<DialogState*>(data));
                xoj::util::GErrorGuard err{};
                GdkRGBA* chosen =
                        gtk_color_dialog_choose_rgba_finish(GTK_COLOR_DIALOG(source), res, xoj::util::out_ptr(err));
                if (!chosen) {
                    return;
                }
                const Color c = Util::GdkRGBA_to_rgb(*chosen);
                gdk_rgba_free(chosen);
                if (state->alive) {
                    (state->self->*state->picked)(c);
                }
            },
            new DialogState{alive.token(), this, picked});
}

void PdfFloatingToolbox::highlightColorCb(GtkButton*, PdfFloatingToolbox* pft) {
    pft->chooseColor(_("Highlight color"), pft->color, &PdfFloatingToolbox::pickHighlightColor);
}

void PdfFloatingToolbox::textColorCb(GtkButton*, PdfFloatingToolbox* pft) {
    pft->chooseColor(_("Annotation text color"), pft->textColor, &PdfFloatingToolbox::pickTextColor);
}

void PdfFloatingToolbox::pickHighlightColor(Color picked) {
    this->color = opaque(picked);
    updateColorButtons();
    auto* control = theMainWindow->getControl();
    auto& tool = control->getToolHandler()->getTool(TOOL_HIGHLIGHTER);
    const auto alpha = tool.getColor().alpha;
    tool.setColor(Color(color.red, color.green, color.blue, alpha));
    if (this->objectSelection) {
        if (auto* selection = theMainWindow->getXournal()->getSelection()) {
            control->getUndoRedoHandler()->addUndoAction(selection->setColor(this->color));
        }
        hide();
        theMainWindow->getXournal()->requestFocus();
    } else if (hasSelection()) {
        highlightCb(nullptr, this);
    }
}

void PdfFloatingToolbox::pickTextColor(Color picked) {
    this->textColor = opaque(picked);
    updateColorButtons();
    theMainWindow->getControl()->getToolHandler()->getTool(TOOL_TEXT).setColor(this->textColor);
    theMainWindow->getXournal()->requestFocus();
}

void PdfFloatingToolbox::hide() {
    if (isHidden())
        return;

    gtk_widget_set_visible(this->floatingToolbox, false);
}

auto PdfFloatingToolbox::getOverlayPosition(GtkOverlay* overlay, GtkWidget* widget, GdkRectangle* allocation,
                                            PdfFloatingToolbox* self) -> gboolean {
    if (widget == self->floatingToolbox) {
        // Get existing width and height
        GtkRequisition natural;
        gtk_widget_get_preferred_size(widget, nullptr, &natural);
        allocation->width = natural.width;
        allocation->height = natural.height;

        // Make sure the "pdfFloatingToolbox" is fully displayed.
        const int gap = 8;

        // Prefer the space above the selection so the toolbar does not cover the next line of text.
        // Flip horizontally near the right edge and fall below the selection near the top edge.

        GtkWidget* scrolledWindow =
                gtk_widget_get_ancestor(self->theMainWindow->getXournal()->getWidget(), GTK_TYPE_SCROLLED_WINDOW);

        const int scrolledWidth = gtk_widget_get_width(scrolledWindow);
        const int scrolledHeight = gtk_widget_get_height(scrolledWindow);

        bool rightOK = self->position.x + allocation->width + gap <= scrolledWidth;
        bool aboveOK = self->position.y >= allocation->height + gap;

        allocation->x = rightOK ? self->position.x + gap : self->position.x - allocation->width - gap;
        allocation->y = aboveOK ? self->position.y - allocation->height - gap : self->position.y + gap;

        // Long translated labels and selections near an edge must not push controls outside the viewport.
        allocation->x = std::clamp(allocation->x, 0, std::max(0, scrolledWidth - allocation->width));
        allocation->y = std::clamp(allocation->y, 0, std::max(0, scrolledHeight - allocation->height));

        graphene_point_t src =
                GRAPHENE_POINT_INIT(static_cast<float>(allocation->x), static_cast<float>(allocation->y));
        graphene_point_t dst{};
        if (gtk_widget_compute_point(scrolledWindow, GTK_WIDGET(overlay), &src, &dst)) {
            allocation->x = round_cast<int>(dst.x);
            allocation->y = round_cast<int>(dst.y);
        }

        return true;
    }

    return false;
}

void PdfFloatingToolbox::cancelSelection() {
    this->pdfElemSelection.reset();
    this->hide();
}

void PdfFloatingToolbox::userCancelSelection() {
    cancelSelection();
    this->theMainWindow->getXournal()->requestFocus();
}

void PdfFloatingToolbox::highlightCb(GtkButton* button, PdfFloatingToolbox* pft) {
    int markerOpacity = pft->theMainWindow->getControl()->getToolHandler()->getSelectPDFTextMarkerOpacity();
    pft->createStrokes(PdfMarkerStyle::POS_TEXT_MIDDLE, PdfMarkerStyle::WIDTH_TEXT_HEIGHT, markerOpacity);
    pft->userCancelSelection();
}

void PdfFloatingToolbox::copyTextCb(GtkButton* button, PdfFloatingToolbox* pft) {
    pft->copyTextToClipboard();
    pft->userCancelSelection();
}

void PdfFloatingToolbox::underlineCb(GtkButton* button, PdfFloatingToolbox* pft) {
    pft->createStrokes(PdfMarkerStyle::POS_TEXT_BOTTOM, PdfMarkerStyle::WIDTH_TEXT_LINE, 230);
    pft->userCancelSelection();
}

void PdfFloatingToolbox::strikethroughCb(GtkButton* button, PdfFloatingToolbox* pft) {
    pft->createStrokes(PdfMarkerStyle::POS_TEXT_MIDDLE, PdfMarkerStyle::WIDTH_TEXT_LINE, 230);
    pft->userCancelSelection();
}

/// An underline that carries the link. The bar stays until there is one: closing the popover changes nothing.
void PdfFloatingToolbox::linkCb(GtkButton*, PdfFloatingToolbox* pft) {
    auto* xournal = pft->theMainWindow->getXournal();
    const auto* view = xournal->getViewFor(xournal->getCurrentPage());
    if (!view || !pft->pdfElemSelection || pft->pdfElemSelection->getSelectedTextRects().empty()) {
        return;
    }
    Range area;
    for (const auto& rect: pft->pdfElemSelection->getSelectedTextRects()) {
        area.addPoint(rect.x1, rect.y1);
        area.addPoint(rect.x2, rect.y2);
    }
    xournal->editLink(*view, {area.minX, area.minY, area.getWidth(), area.getHeight()},
                      {.current = LinkTargetPtr{}, .apply = [pft, alive = pft->alive.token()](LinkTargetPtr target) {
                           if (alive && pft->hasSelection()) {
                               pft->createStrokes(PdfMarkerStyle::POS_TEXT_BOTTOM, PdfMarkerStyle::WIDTH_TEXT_LINE, 230,
                                                  target);
                               pft->userCancelSelection();
                           }
                       }});
}

void PdfFloatingToolbox::show() {
    if (!gtk_widget_get_visible(this->floatingToolbox)) {
        gtk_widget_set_visible(this->floatingToolbox, true);
    } else if (this->overlay) {
        gtk_widget_queue_allocate(GTK_WIDGET(this->overlay.get()));
    }
    // A selected highlight can only be recolored: what acts on text goes away
    gtk_widget_set_visible(theMainWindow->get("pdfTbTextActions"), !this->objectSelection);
    gtk_widget_set_visible(theMainWindow->get("pdfTbHighlight"), !this->objectSelection);
    auto* palette = theMainWindow->get("pdfTbPalette");
    const auto* description = objectSelection ? _("Recolor selected highlight") : _("Highlight colors");
    gtk_widget_set_tooltip_text(palette, description);
    xoj::util::gtk::setAccessibleLabel(palette, description);
}

void PdfFloatingToolbox::copyTextToClipboard() {
    if (!this->pdfElemSelection) {
        return;
    }
    GdkClipboard* clipboard = gtk_widget_get_clipboard(this->theMainWindow->getWindow());
    if (const std::string& text = this->pdfElemSelection->getSelectedText(); !text.empty()) {
        gdk_clipboard_set_text(clipboard, text.c_str());
    }
}

void PdfFloatingToolbox::createStrokes(PdfMarkerStyle position, PdfMarkerStyle width, int markerOpacity,
                                       const LinkTargetPtr& link) {
    if (!this->pdfElemSelection) {
        return;
    }
    const size_t pdfPageNo = this->pdfElemSelection->getSelectionPageNr();
    const size_t currentPage = theMainWindow->getXournal()->getCurrentPage();

    // Get the PDF page that the current page corresponds to.
    // It should be the same as the PDF page of the selection.
    auto doc = this->theMainWindow->getControl()->getDocument();
    doc->lock_shared();
    PageRef currentPageRef = doc->getPage(currentPage);
    const size_t pdfPageOfCurrentPage = currentPageRef ? currentPageRef->getPdfPageNr() : npos;
    const XojPdfPageSPtr pdfPage = pdfPageOfCurrentPage == pdfPageNo ? doc->getPdfPage(pdfPageNo) : nullptr;
    doc->unlock_shared();

    if (!currentPageRef || pdfPageOfCurrentPage != pdfPageNo) {
        // There's probably a bug that violates our assumptions, so no-op.
        g_warning("The current page's PDF page is not the same as the PDF page of the selection!");
        return;
    }

    const int pageRotation = pdfPage ? pdfPage->getRotation() : 0;
    const bool vertical = (pageRotation == 90 || pageRotation == 270);

    const auto textRects = this->pdfElemSelection->getSelectedTextRects();
    if (textRects.empty()) {
        return;
    }

    auto* control = this->theMainWindow->getControl();
    PageRef page = control->getCurrentPage();
    Layer* layer = page->getSelectedLayer();

    Range dirtyRange;
    Range recolorRange;
    std::vector<const Element*> strokes;
    EditRecorder edit(*doc);
    auto colorUndo = std::make_unique<ColorUndoAction>(page, layer);
    bool recolored = false;

    const bool canUpdateExistingHighlight =
            position == PdfMarkerStyle::POS_TEXT_MIDDLE && width == PdfMarkerStyle::WIDTH_TEXT_HEIGHT;
    const Color strokeColor = canUpdateExistingHighlight ? this->color : this->textColor;

    std::optional<EditRecorder::Together> together(edit);
    for (XojPdfRectangle rect: textRects) {
        const double left = std::min(rect.x1, rect.x2);
        const double right = std::max(rect.x1, rect.x2);
        const double top = std::min(rect.y1, rect.y2);
        const double bottom = std::max(rect.y1, rect.y2);
        const double midX = (left + right) / 2;
        const double midY = (top + bottom) / 2;

        // Pick endpoints and stroke thickness according to the page's clockwise rotation (0, 90, 180, 270).
        double w = 1.0;
        Point p0;
        Point p1;
        if (vertical) {
            w = width == PdfMarkerStyle::WIDTH_TEXT_LINE ? 1.0 : (right - left);
            // At 90° CW text runs top-to-bottom so its baseline (bottom) is on the left;
            // at 270° CW text runs bottom-to-top so its baseline is on the right.
            const double baselineX = pageRotation == 90 ? left : right;
            const double toplineX = pageRotation == 90 ? right : left;
            const double lineX = position == PdfMarkerStyle::POS_TEXT_BOTTOM ? baselineX :
                                 position == PdfMarkerStyle::POS_TEXT_MIDDLE ? midX :
                                                                               toplineX;
            p0 = Point(lineX, top, Point::NO_PRESSURE);
            p1 = Point(lineX, bottom, Point::NO_PRESSURE);
        } else {
            w = width == PdfMarkerStyle::WIDTH_TEXT_LINE ? 1.0 : (bottom - top);
            // At 180° text is upside down, so its baseline (bottom) is at the top edge.
            const double baselineY = pageRotation == 180 ? top : bottom;
            const double toplineY = pageRotation == 180 ? bottom : top;
            const double lineY = position == PdfMarkerStyle::POS_TEXT_BOTTOM ? baselineY :
                                 position == PdfMarkerStyle::POS_TEXT_MIDDLE ? midY :
                                                                               toplineY;
            p0 = Point(left, lineY, Point::NO_PRESSURE);
            p1 = Point(right, lineY, Point::NO_PRESSURE);
        }

        bool foundExistingHighlight = false;
        if (canUpdateExistingHighlight) {
            for (auto& element: layer->getElements()) {
                auto* existingStroke = dynamic_cast<Stroke*>(element.get());
                if (!existingStroke || !isPdfHighlightForRect(*existingStroke, rect)) {
                    continue;
                }

                const Color oldColor = existingStroke->getColor();
                if (oldColor != strokeColor) {
                    existingStroke->setColor(strokeColor);
                    colorUndo->addStroke(existingStroke, oldColor, strokeColor);
                    recolorRange = recolorRange.unite(Range(existingStroke->getBoundingBox()));
                    recolored = true;
                }
                foundExistingHighlight = true;
                break;
            }
        }

        if (foundExistingHighlight) {
            continue;
        }

        auto stroke = std::make_unique<Stroke>();
        stroke->setColor(strokeColor);
        stroke->setFill(markerOpacity);
        stroke->setToolType(StrokeTool::HIGHLIGHTER);
        stroke->setWidth(w);
        stroke->addPoint(p0);
        stroke->addPoint(p1);
        stroke->setStrokeCapStyle(StrokeCapStyle::BUTT);
        stroke->setLink(link);

        if (vertical) {
            dirtyRange.addPoint(p0.x - 0.5 * w, p0.y);
            dirtyRange.addPoint(p1.x + 0.5 * w, p1.y);
        } else {
            dirtyRange.addPoint(p0.x, p0.y - 0.5 * w);
            dirtyRange.addPoint(p1.x, p1.y + 0.5 * w);
        }

        strokes.push_back(edit.insert(page, *layer, std::move(stroke)));
    }
    together.reset();

    if (!strokes.empty()) {
        page->fireElementsChanged(strokes, dirtyRange);
    }
    if (recolored) {
        page->fireRangeChanged(recolorRange);
    }

    auto marks = edit.finish(_("Draw stroke"));
    if (recolored) {
        auto both = std::make_unique<GroupUndoAction>();
        both->addAction(std::move(colorUndo));
        if (marks) {
            both->addAction(std::move(marks));
        }
        marks = std::move(both);
    }
    control->getUndoRedoHandler()->addUndoAction(std::move(marks));
}

void PdfFloatingToolbox::switchSelectTypeCb(GtkButton* button, PdfFloatingToolbox* pft) {
    if (!pft->pdfElemSelection) {
        return;
    }
    auto* toolHandler = pft->theMainWindow->getControl()->getToolHandler();
    const ToolType activeType = toolHandler->getToolType();
    ToolType type = activeType;

    if (activeType == ToolType::TOOL_SMART_SELECT) {
        type = pft->selectionStyle == XojPdfPageSelectionStyle::Linear ? ToolType::TOOL_SELECT_PDF_TEXT_RECT :
                                                                         ToolType::TOOL_SELECT_PDF_TEXT_LINEAR;
    } else {
        type = activeType == ToolType::TOOL_SELECT_PDF_TEXT_LINEAR ? ToolType::TOOL_SELECT_PDF_TEXT_RECT :
                                                                     ToolType::TOOL_SELECT_PDF_TEXT_LINEAR;
    }

    // Smart Select remains the active tool while the toolbox changes only
    // the style used to recompute the current PDF selection.
    if (activeType != ToolType::TOOL_SMART_SELECT) {
        pft->theMainWindow->getControl()->getToolController().selectTool(type);
    }

    pft->selectionStyle = PdfElemSelection::selectionStyleForToolType(type);
    pft->pdfElemSelection->setToolType(type);
    pft->pdfElemSelection->finalizeSelection(pft->selectionStyle);
}

bool PdfFloatingToolbox::isHidden() const { return !gtk_widget_is_visible(this->floatingToolbox); }
