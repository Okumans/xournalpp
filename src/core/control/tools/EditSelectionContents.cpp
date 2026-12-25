#include "EditSelectionContents.h"

#include <algorithm>   // for min, max, transform
#include <array>       // for array
#include <cmath>       // for abs, isnan, sqrt
#include <cstdint>     // for uint8_t
#include <functional>  // for function
#include <iterator>    // for back_insert_iterator
#include <limits>      // for numeric_limits
#include <memory>      // for make_unique, __shar...
#include <optional>    // for nullopt
#include <unordered_map>
#include <unordered_set>  // for unordered_set
#include <utility>

#include <glib.h>  // for g_idle_add, g_sourc...

#include "control/Control.h"                      // for Control
#include "control/settings/Settings.h"            // for Settings
#include "control/stylebar/StyleBarModel.h"       // for StyleEdit, applyEdit
#include "control/tools/CursorSelectionType.h"    // for CURSOR_SELECTION_TO...
#include "control/tools/SelectionTransform.h"     // for SelectionTransform
#include "gui/MediaAnimationController.h"         // for MediaAnimationController
#include "gui/PageView.h"                         // for XojPageView
#include "gui/XournalView.h"                      // for XournalView
#include "model/Element.h"                        // for Element, Element::I...
#include "model/Layer.h"                          // for Layer
#include "model/LineStyle.h"                      // for LineStyle
#include "model/Shape.h"                          // for Shape
#include "model/ShapeBinding.h"                   // for bindTargetGeometry
#include "model/ShapeLabelLayout.h"               // for sameLabel
#include "model/Stroke.h"                         // for Stroke, StrokeTool...
#include "model/Text.h"                           // for Text
#include "model/XojPage.h"                        // for XojPage
#include "undo/ColorUndoAction.h"                 // for ColorUndoAction
#include "undo/DeleteUndoAction.h"                // for DeleteUndoAction
#include "undo/FillUndoAction.h"                  // for FillUndoAction
#include "undo/FontUndoAction.h"                  // for FontUndoAction
#include "undo/GroupUndoAction.h"                 // for GroupUndoAction
#include "undo/InsertUndoAction.h"                // for InsertsUndoAction
#include "undo/LineStyleUndoAction.h"             // for LineStyleUndoAction
#include "undo/LinkUndoAction.h"                  // for LinkUndoAction
#include "undo/MoveUndoAction.h"                  // for MoveUndoAction
#include "undo/RotateUndoAction.h"                // for RotateUndoAction
#include "undo/ScaleUndoAction.h"                 // for ScaleUndoAction
#include "undo/ShapeBindingUndoAction.h"          // for ShapeBindingUndoAction
#include "undo/ShapeLabelUndoAction.h"            // for ShapeLabelUndoAction
#include "undo/ShapeStyleUndoAction.h"            // for ShapeStyleUndoAction
#include "undo/SizeUndoAction.h"                  // for SizeUndoAction
#include "undo/TextStyleUndoAction.h"             // for TextStyleUndoAction
#include "undo/UndoRedoHandler.h"                 // for UndoRedoHandler
#include "util/Assert.h"                          // for xoj_assert
#include "util/glib_casts.h"                      // for wrap_v
#include "util/safe_casts.h"                      // for as_signed, ceil_cast
#include "util/serializing/ObjectInputStream.h"   // for ObjectInputStream
#include "util/serializing/ObjectOutputStream.h"  // for ObjectOutputStream
#include "view/ElementContainerView.h"            // for ElementContainerView
#include "view/View.h"                            // for Context

class XojFont;

using std::vector;
using xoj::util::Rectangle;

EditSelectionContents::EditSelectionContents(Rectangle<double> bounds, Rectangle<double> snappedBounds,
                                             const PageRef& sourcePage, Layer* sourceLayer, XojPageView* sourceView):
        originalBounds(bounds),
        lastBounds(bounds),
        lastSnappedBounds(snappedBounds),
        sourcePage(sourcePage),
        sourceLayer(sourceLayer),
        sourceView(sourceView),
        xournal(sourceView ? sourceView->getXournal() : nullptr) {

    if (this->xournal) {
        this->restoreLineWidth = this->xournal->getControl()->getSettings()->getRestoreLineWidthEnabled();
    }
}

EditSelectionContents::~EditSelectionContents() {
    this->rescaleId.cancel();
    deleteViewBuffer();
}

/**
 * Add an element to the this selection
 */
void EditSelectionContents::addElement(ElementPtr e, Element::Index order) {
    xoj_assert(this->selected.size() == this->insertionOrder.size());
    this->selected.emplace_back(e.get());
    this->insertionOrder.emplace(std::upper_bound(this->insertionOrder.begin(), this->insertionOrder.end(), order),  //
                                 std::move(e), order);
}

void EditSelectionContents::replaceInsertionOrder(InsertionOrder newInsertionOrder) {
    this->selected.clear();
    this->selected.reserve(newInsertionOrder.size());
    std::transform(begin(newInsertionOrder), end(newInsertionOrder), std::back_inserter(this->selected),
                   [](auto const& e) { return e.e.get(); });
    this->insertionOrder = std::move(newInsertionOrder);
}

auto EditSelectionContents::stealInsertionOrder() -> InsertionOrder { return std::move(this->insertionOrder); }

/**
 * Returns all containing elements of this selection
 */
auto EditSelectionContents::getElementsView() const -> xoj::util::PointerContainerView<std::vector<Element*>> {
    return this->selected;
}

void EditSelectionContents::forEachElement(std::function<void(const Element*)> f) const {
    for (auto const& e: this->selected) {
        f(e);
    }
}

/**
 * Returns the insert order of this selection
 */
auto EditSelectionContents::getInsertionOrder() const -> const InsertionOrder& { return this->insertionOrder; }

namespace {
/// Merges the undo actions of the strokes and of the shapes of a selection: one action for the user
auto combineUndoActions(UndoActionPtr strokes, UndoActionPtr shapes) -> UndoActionPtr {
    if (!strokes) {
        return shapes;
    }
    if (!shapes) {
        return strokes;
    }
    auto group = std::make_unique<GroupUndoAction>();
    group->addAction(std::move(strokes));
    group->addAction(std::move(shapes));
    return group;
}
}  // namespace

void EditSelectionContents::repaintAfterChange() {
    this->deleteViewBuffer();
    if (this->sourceView) {
        this->sourceView->getXournal()->repaintSelection();
    }
}

/**
 * Sets the tool size for pen or eraser, returs an undo action
 * (or nullptr if nothing is done)
 */
auto EditSelectionContents::setSize(double thicknessPen, double thicknessHighlighter, double thicknessEraser,
                                    double thicknessShape) -> UndoActionPtr {
    auto undo = std::make_unique<SizeUndoAction>(this->sourcePage, this->sourceLayer);
    auto shapeUndo = std::make_unique<ShapeStyleUndoAction>(this->sourcePage, this->sourceLayer);

    bool found = false;
    bool foundShape = false;

    for (Element* e: this->selected) {
        if (e->getType() == ELEMENT_STROKE) {
            auto* s = dynamic_cast<Stroke*>(e);
            StrokeTool tool = s->getToolType();

            double originalWidth = s->getWidth();

            size_t pointCount = s->getPointCount();
            vector<double> originalPressure = SizeUndoAction::getPressure(s);

            if (tool == StrokeTool::PEN) {
                s->setWidth(thicknessPen);
            } else if (tool == StrokeTool::HIGHLIGHTER) {
                s->setWidth(thicknessHighlighter);
            } else if (tool == StrokeTool::ERASER) {
                s->setWidth(thicknessEraser);
            }

            // scale the stroke
            double factor = s->getWidth() / originalWidth;
            s->scalePressure(factor);

            // save the new pressure
            vector<double> newPressure = SizeUndoAction::getPressure(s);

            undo->addStroke(s, originalWidth, s->getWidth(), originalPressure, newPressure, pointCount);
            found = true;
        } else if (e->getType() == ELEMENT_SHAPE) {
            auto* sh = static_cast<Shape*>(e);
            xoj::stylebar::ShapeLook before{sh->getColor(), sh->getStyle()};
            xoj::stylebar::ShapeLook after = before;
            after.style.width = thicknessShape;
            if (after == before) {
                continue;
            }
            sh->setStyle(after.style);
            shapeUndo->add(sh, std::move(before), std::move(after));
            foundShape = true;
        }
    }

    if (found || foundShape) {
        repaintAfterChange();
        return combineUndoActions(found ? UndoActionPtr(std::move(undo)) : nullptr,
                                  foundShape ? UndoActionPtr(std::move(shapeUndo)) : nullptr);
    }

    return nullptr;
}

/**
 * Fills the stroke, return an undo action
 * (Or nullptr if nothing done, e.g. because there is only an image)
 */
auto EditSelectionContents::setFill(int alphaPen, int alphaHighligther, int alphaShape) -> UndoActionPtr {
    auto undo = std::make_unique<FillUndoAction>(this->sourcePage, this->sourceLayer);
    auto shapeUndo = std::make_unique<ShapeStyleUndoAction>(this->sourcePage, this->sourceLayer);

    bool found = false;
    bool foundShape = false;

    for (Element* e: this->selected) {
        if (e->getType() == ELEMENT_STROKE) {
            auto* s = dynamic_cast<Stroke*>(e);
            StrokeTool tool = s->getToolType();
            int newFill = 128;

            if (tool == StrokeTool::PEN) {
                newFill = alphaPen;
            } else if (tool == StrokeTool::HIGHLIGHTER) {
                newFill = alphaHighligther;
            } else {
                continue;
            }

            if (newFill == s->getFill()) {
                continue;
            }

            const int originalFill = s->getFill();  // -1: none, else the alpha
            s->setFill(newFill);

            undo->addStroke(s, originalFill, newFill);
            found = true;
        } else if (e->getType() == ELEMENT_SHAPE) {
            auto* sh = static_cast<Shape*>(e);
            xoj::stylebar::ShapeLook before{sh->getColor(), sh->getStyle()};
            xoj::stylebar::ShapeLook after = before;
            if (alphaShape >= 0) {
                Color fill = sh->getColor();
                fill.alpha = static_cast<uint8_t>(std::min(alphaShape, 255));
                after.style.fill = fill;
            } else {
                after.style.fill = std::nullopt;
            }
            if (after == before) {
                continue;
            }
            sh->setStyle(after.style);
            shapeUndo->add(sh, std::move(before), std::move(after));
            foundShape = true;
        }
    }

    if (found || foundShape) {
        repaintAfterChange();
        return combineUndoActions(found ? UndoActionPtr(std::move(undo)) : nullptr,
                                  foundShape ? UndoActionPtr(std::move(shapeUndo)) : nullptr);
    }

    return nullptr;
}

/**
 * Sets the font of all containing text elements, return an undo action
 * (or nullptr if there are no Text elements)
 */
auto EditSelectionContents::setFont(const XojFont& font) -> UndoActionPtr {
    auto undo = std::make_unique<FontUndoAction>(this->sourcePage, this->sourceLayer);
    bool foundOne = false;

    for (Element* e: this->selected) {
        if (e->getType() == ELEMENT_TEXT) {
            Text* t = dynamic_cast<Text*>(e);
            undo->addStroke(t, t->getFont(), font);
            t->setFont(font);
            foundOne = true;
        }
    }

    if (foundOne) {
        repaintAfterChange();
        return undo;
    }

    return nullptr;
}

/**
 * Set the line style of all strokes, return an undo action
 * (Or nullptr if nothing done)
 */
auto EditSelectionContents::setLineStyle(LineStyle style) -> UndoActionPtr {
    auto undo = std::make_unique<LineStyleUndoAction>(this->sourcePage, this->sourceLayer);
    auto shapeUndo = std::make_unique<ShapeStyleUndoAction>(this->sourcePage, this->sourceLayer);

    bool found = false;
    bool foundShape = false;

    for (Element* e: this->selected) {
        if (e->getType() == ELEMENT_STROKE) {
            auto s = static_cast<Stroke*>(e);
            auto lastLineStyle = s->getLineStyle();
            s->setLineStyle(style);
            undo->addStroke(s, lastLineStyle, s->getLineStyle());

            found = true;
        } else if (e->getType() == ELEMENT_SHAPE) {
            auto* sh = static_cast<Shape*>(e);
            xoj::stylebar::ShapeLook before{sh->getColor(), sh->getStyle()};
            xoj::stylebar::ShapeLook after = before;
            after.style.lineStyle = style;
            if (after == before) {
                continue;
            }
            sh->setStyle(after.style);
            shapeUndo->add(sh, std::move(before), std::move(after));
            foundShape = true;
        }
    }

    if (found || foundShape) {
        repaintAfterChange();
        return combineUndoActions(found ? UndoActionPtr(std::move(undo)) : nullptr,
                                  foundShape ? UndoActionPtr(std::move(shapeUndo)) : nullptr);
    }

    return nullptr;
}

namespace {
/// Applies the shape fields of the edit to a shape, recording the undo. @return whether the shape changed
bool applyEditToShape(Shape* sh, const xoj::stylebar::StyleEdit& edit, ShapeStyleUndoAction& undo) {
    xoj::stylebar::ShapeLook before{sh->getColor(), sh->getStyle()};
    xoj::stylebar::ShapeLook after = xoj::stylebar::applyEdit(sh->getKind(), before, edit);

    // The label look is changed on a copy that goes back through setLabel (which regrows the box): only for a
    // label whose look really changes, because setLabel commits the frame height as the unfitted one
    std::optional<ShapeStyleUndoAction::LabelChange> labelChange;
    std::unique_ptr<Text> newLabel;
    if (edit.touchesLabel() && sh->getLabel()) {
        newLabel = sh->getLabel()->cloneText();
        xoj::stylebar::applyLabelEdit(sh->getKind(), *newLabel, edit);
        if (xoj::shape::sameLabel(sh->getLabel(), newLabel.get())) {
            newLabel.reset();
        }
    }
    if (after == before && !newLabel) {
        return false;
    }

    sh->setColor(after.color);
    sh->setStyle(after.style);
    if (newLabel) {
        ShapeStyleUndoAction::LabelChange change;
        change.before = sh->getLabel()->cloneText();
        change.beforeGeometry = sh->getGeometry();
        sh->setLabel(std::move(newLabel));
        change.after = sh->getLabel()->cloneText();
        change.afterGeometry = sh->getGeometry();
        const auto& f0 = change.beforeGeometry.frame;
        const auto& f1 = change.afterGeometry.frame;
        if (sh->isClosed() && f0.centre == f1.centre && f0.width == f1.width && f0.height == f1.height &&
            f0.angle == f1.angle) {
            change.afterGeometry = change.beforeGeometry;
        }
        labelChange = std::move(change);
    }
    if (labelChange) {
        undo.add(sh, std::move(before), std::move(after), std::move(*labelChange));
    } else {
        undo.add(sh, std::move(before), std::move(after));
    }
    return true;
}

bool sameLook(const TextStyleUndoAction::Look& a, const TextStyleUndoAction::Look& b) {
    return a.font == b.font && a.color == b.color && a.align == b.align && a.justify == b.justify && a.runs == b.runs;
}

bool applyEditToText(Text* t, const xoj::stylebar::StyleEdit& edit, TextStyleUndoAction& undo) {
    auto before = TextStyleUndoAction::Look::of(*t);
    xoj::stylebar::applyTextEdit(*t, edit);
    auto after = TextStyleUndoAction::Look::of(*t);
    if (sameLook(before, after)) {
        return false;
    }
    undo.add(t, std::move(before), std::move(after));
    return true;
}
}  // namespace

auto EditSelectionContents::applyTextStyleEdit(const xoj::stylebar::StyleEdit& edit) -> UndoActionPtr {
    auto undo = std::make_unique<TextStyleUndoAction>(this->sourcePage, this->sourceLayer);
    for (Element* e: this->selected) {
        if (e->getType() == ELEMENT_TEXT) {
            applyEditToText(static_cast<Text*>(e), edit, *undo);
        }
    }
    if (undo->empty()) {
        return nullptr;
    }
    repaintAfterChange();
    return undo;
}

auto EditSelectionContents::setTextAlignment(TextAlignment::Value alignment) -> UndoActionPtr {
    xoj::stylebar::StyleEdit edit;
    edit.textAlignment = alignment;
    return applyTextStyleEdit(edit);
}

auto EditSelectionContents::setTextJustify(bool justify) -> UndoActionPtr {
    xoj::stylebar::StyleEdit edit;
    edit.textJustify = justify;
    return applyTextStyleEdit(edit);
}

auto EditSelectionContents::setTextBold(bool bold) -> UndoActionPtr {
    xoj::stylebar::StyleEdit edit;
    edit.bold = bold;
    return applyTextStyleEdit(edit);
}

auto EditSelectionContents::setTextItalic(bool italic) -> UndoActionPtr {
    xoj::stylebar::StyleEdit edit;
    edit.italic = italic;
    return applyTextStyleEdit(edit);
}

auto EditSelectionContents::setTextInlineAttribute(Text::InlineAttribute attribute, bool enabled) -> UndoActionPtr {
    xoj::stylebar::StyleEdit edit;
    switch (attribute) {
        case Text::UNDERLINE:
            edit.underline = enabled;
            break;
        case Text::STRIKETHROUGH:
            edit.strikethrough = enabled;
            break;
        case Text::SUPERSCRIPT:
            edit.superscript = enabled;
            break;
        case Text::SUBSCRIPT:
            edit.subscript = enabled;
            break;
    }
    return applyTextStyleEdit(edit);
}

auto EditSelectionContents::setTextFontFamily(const std::string& family) -> UndoActionPtr {
    xoj::stylebar::StyleEdit edit;
    edit.fontFamily = family;
    return applyTextStyleEdit(edit);
}

auto EditSelectionContents::setTextFontSize(double size) -> UndoActionPtr {
    xoj::stylebar::StyleEdit edit;
    edit.fontSize = size;
    return applyTextStyleEdit(edit);
}

auto EditSelectionContents::setLink(const LinkTargetPtr& target) -> UndoActionPtr {
    auto action = std::make_unique<LinkUndoAction>(this->sourcePage);
    for (Element* e: this->selected) {
        if (!sameTarget(e->getLink(), target)) {
            action->add(e, e->getLink(), target);
            e->setLink(target);
        }
    }
    if (action->empty()) {
        return nullptr;
    }
    repaintAfterChange();
    return action;
}

auto EditSelectionContents::applyStyleEdit(const xoj::stylebar::StyleEdit& edit,
                                           const xoj::stylebar::StyleApplyContext& ctx) -> UndoActionPtr {
    using xoj::stylebar::StyleEdit;
    auto shapeUndo = std::make_unique<ShapeStyleUndoAction>(this->sourcePage, this->sourceLayer);
    auto colorUndo = std::make_unique<ColorUndoAction>(this->sourcePage, this->sourceLayer);
    auto sizeUndo = std::make_unique<SizeUndoAction>(this->sourcePage, this->sourceLayer);
    auto fillUndo = std::make_unique<FillUndoAction>(this->sourcePage, this->sourceLayer);
    auto lineStyleUndo = std::make_unique<LineStyleUndoAction>(this->sourcePage, this->sourceLayer);
    auto textUndo = std::make_unique<TextStyleUndoAction>(this->sourcePage, this->sourceLayer);
    bool foundColor = false;
    bool foundSize = false;
    bool foundFill = false;
    bool foundLineStyle = false;

    // A text takes the stroke colour as its text colour
    StyleEdit textEdit = edit;
    if (!textEdit.textColor && edit.color) {
        textEdit.textColor = edit.color;
    }

    for (Element* e: this->selected) {
        switch (e->getType()) {
            case ELEMENT_SHAPE: {
                StyleEdit shapeEdit = edit;
                if (ctx.widths) {
                    shapeEdit.width = ctx.widths->shape;
                }
                applyEditToShape(static_cast<Shape*>(e), shapeEdit, *shapeUndo);
                break;
            }
            case ELEMENT_TEXT:
                applyEditToText(static_cast<Text*>(e), textEdit, *textUndo);
                break;
            case ELEMENT_STROKE: {
                auto* s = static_cast<Stroke*>(e);
                const StrokeTool tool = s->getToolType();
                const bool drawn = tool == StrokeTool::PEN || tool == StrokeTool::HIGHLIGHTER;

                if (edit.color) {
                    Color c = *edit.color;
                    c.alpha = s->getColor().alpha;  // The highlighter keeps its transparency
                    if (c != s->getColor()) {
                        colorUndo->addStroke(s, s->getColor(), c);
                        s->setColor(c);
                        foundColor = true;
                    }
                }
                if (drawn && (edit.strokeFill || edit.strokeFillAlpha)) {
                    const int oldFill = s->getFill();
                    const bool wasOn = oldFill != -1;
                    const bool on = edit.strokeFill.value_or(wasOn);
                    const int defaultAlpha = tool == StrokeTool::PEN ? ctx.penFillAlpha : ctx.highlighterFillAlpha;
                    const int newFill = !on                  ? -1 :
                                        edit.strokeFillAlpha ? *edit.strokeFillAlpha :
                                        wasOn                ? oldFill :
                                                               defaultAlpha;
                    if (newFill != oldFill && (wasOn || edit.strokeFill)) {
                        fillUndo->addStroke(s, oldFill, newFill);
                        s->setFill(newFill);
                        foundFill = true;
                    }
                }
                std::optional<double> width = edit.width;
                if (ctx.widths) {
                    width = tool == StrokeTool::PEN         ? std::optional(ctx.widths->pen) :
                            tool == StrokeTool::HIGHLIGHTER ? std::optional(ctx.widths->highlighter) :
                                                              std::nullopt;
                }
                if (drawn && width && std::isfinite(*width) && *width > 0 && std::abs(*width - s->getWidth()) > 1e-9 &&
                    s->getPointCount() >= 2) {
                    const double originalWidth = s->getWidth();
                    const size_t pointCount = s->getPointCount();
                    std::vector<double> originalPressure = SizeUndoAction::getPressure(s);
                    s->setWidth(*width);
                    s->scalePressure(s->getWidth() / originalWidth);
                    sizeUndo->addStroke(s, originalWidth, s->getWidth(), originalPressure,
                                        SizeUndoAction::getPressure(s), pointCount);
                    foundSize = true;
                }
                // The highlighter has no line style
                if (tool == StrokeTool::PEN && edit.lineStyle && !(s->getLineStyle() == *edit.lineStyle)) {
                    lineStyleUndo->addStroke(s, s->getLineStyle(), *edit.lineStyle);
                    s->setLineStyle(*edit.lineStyle);
                    foundLineStyle = true;
                }
                break;
            }
            default:
                break;
        }
    }

    std::vector<UndoActionPtr> actions;
    if (!shapeUndo->empty()) {
        actions.push_back(std::move(shapeUndo));
    }
    if (foundColor) {
        actions.push_back(std::move(colorUndo));
    }
    if (foundSize) {
        actions.push_back(std::move(sizeUndo));
    }
    if (foundFill) {
        actions.push_back(std::move(fillUndo));
    }
    if (foundLineStyle) {
        actions.push_back(std::move(lineStyleUndo));
    }
    if (!textUndo->empty()) {
        actions.push_back(std::move(textUndo));
    }
    if (actions.empty()) {
        return nullptr;
    }
    repaintAfterChange();
    if (actions.size() == 1) {
        return std::move(actions.front());
    }
    auto group = std::make_unique<GroupUndoAction>();
    for (auto& action: actions) {
        group->addAction(std::move(action));
    }
    return group;
}

/**
 * Set the color of all elements, return an undo action
 * (Or nullptr if nothing done, e.g. because there is only an image)
 */
auto EditSelectionContents::setColor(Color color) -> UndoActionPtr {
    auto undo = std::make_unique<ColorUndoAction>(this->sourcePage, this->sourceLayer);

    bool found = false;

    for (Element* e: this->selected) {
        if (e->getType() == ELEMENT_TEXT || e->getType() == ELEMENT_STROKE || e->getType() == ELEMENT_SHAPE) {
            auto lastColor = e->getColor();
            undo->addStroke(e, lastColor, color);
            e->setColor(color);

            found = true;
        }
    }

    if (found) {
        repaintAfterChange();

        return undo;
    }

    return nullptr;
}

/**
 * Fills the undo item if the selection is deleted
 * the selection is cleared after
 */
void EditSelectionContents::fillUndoItem(DeleteUndoAction* undo) {
    Layer* layer = this->sourceLayer;

    for (auto& [e, pos]: this->insertionOrder) {
        undo->addElement(layer, std::move(e), pos);
    }

    this->selected.clear();
    this->insertionOrder.clear();
}

/**
 * Callback to redrawing the buffer asynchron
 */
auto EditSelectionContents::repaintSelection(EditSelectionContents* selection) -> bool {
    selection->rescaleId.consume();
    // delete the selection buffer, force a redraw
    selection->deleteViewBuffer();
    selection->sourceView->getXournal()->repaintSelection();

    return false;
}

/**
 * Delete our internal View buffer,
 * it will be recreated when the selection is painted next time
 */
void EditSelectionContents::deleteViewBuffer() {
    if (this->crBuffer) {
        cairo_surface_destroy(this->crBuffer);
        this->crBuffer = nullptr;
    }
}

void EditSelectionContents::invalidateRenderBuffer() { this->deleteViewBuffer(); }

auto EditSelectionContents::transformFor(const xoj::util::Rectangle<double>& bounds,
                                         const xoj::util::Rectangle<double>& snappedBounds, double rotation) const
        -> SelectionTransform {
    SelectionTransform t;
    t.mx = bounds.x - this->originalBounds.x;
    t.my = bounds.y - this->originalBounds.y;
    const bool hasNonZeroOrigin = this->originalBounds.width != 0.0 && this->originalBounds.height != 0.0;
    t.scale = hasNonZeroOrigin &&
              (bounds.width != this->originalBounds.width || bounds.height != this->originalBounds.height);
    if (t.scale) {
        t.sx0 = bounds.x;
        t.sy0 = bounds.y;
        t.fx = bounds.width / this->originalBounds.width;
        t.fy = bounds.height / this->originalBounds.height;
    }
    t.rotate = (std::abs(rotation) > std::numeric_limits<double>::epsilon());
    if (t.rotate) {
        t.rx = snappedBounds.x + this->lastSnappedBounds.width / 2;
        t.ry = snappedBounds.y + this->lastSnappedBounds.height / 2;
        t.angle = rotation;
    }
    t.restoreLineWidth = this->restoreLineWidth;
    return t;
}

void EditSelectionContents::applyTransform(const xoj::util::Rectangle<double>& bounds,
                                           const xoj::util::Rectangle<double>& snappedBounds, double rotation) {
    const SelectionTransform t = this->transformFor(bounds, snappedBounds, rotation);
    if (t.isIdentity()) {
        return;
    }
    for (auto&& [e, _]: this->insertionOrder) {
        t.apply(*e);
    }
}

InsertionOrder EditSelectionContents::makeMoveEffective(const xoj::util::Rectangle<double>& bounds,
                                                        const xoj::util::Rectangle<double>& snappedBounds,
                                                        double rotation) {
    this->applyTransform(bounds, snappedBounds, rotation);
    this->selected.clear();
    return std::move(this->insertionOrder);
}

void EditSelectionContents::resetFrame(const xoj::util::Rectangle<double>& bounds,
                                       const xoj::util::Rectangle<double>& snappedBounds) {
    this->originalBounds = bounds;
    this->lastBounds = bounds;
    this->lastSnappedBounds = snappedBounds;
    this->rotation = 0;
    this->lastRotation = 0;
    // The next paint draws the elements from where they are now
    this->relativeX = UNSET_RELATIVE;
    this->relativeY = UNSET_RELATIVE;
    this->deleteViewBuffer();
}

auto EditSelectionContents::getOriginalX() const -> double { return this->originalBounds.x; }

auto EditSelectionContents::getOriginalY() const -> double { return this->originalBounds.y; }

auto EditSelectionContents::getOriginalBounds() const -> Rectangle<double> {
    return Rectangle<double>{this->originalBounds};
}

auto EditSelectionContents::getSourceView() -> XojPageView* { return this->sourceView; }


void EditSelectionContents::updateContent(Rectangle<double> bounds, Rectangle<double> snappedBounds, double rotation,
                                          Layer* layer, const PageRef& targetPage, UndoRedoHandler* undo,
                                          CursorSelectionType type) {
    double mx = snappedBounds.x - this->lastSnappedBounds.x;
    double my = snappedBounds.y - this->lastSnappedBounds.y;
    bool move = mx != 0 || my != 0;

    this->rotation = rotation;

    double fx = snappedBounds.width / this->lastSnappedBounds.width;
    double fy = snappedBounds.height / this->lastSnappedBounds.height;

    bool rotate = (std::abs(this->rotation - this->lastRotation) > std::numeric_limits<double>::epsilon());
    bool scale = (snappedBounds.width != this->lastSnappedBounds.width ||
                  snappedBounds.height != this->lastSnappedBounds.height);

    std::vector<UndoActionPtr> primaryActions;
    if (type == CURSOR_SELECTION_MOVE && move) {
        primaryActions.push_back(std::make_unique<MoveUndoAction>(this->sourceLayer, this->sourcePage, this->selected,
                                                                  mx, my, layer, targetPage,
                                                                  refInsertionOrder(this->insertionOrder)));
    } else if (type == CURSOR_SELECTION_ROTATE && rotate) {
        primaryActions.push_back(std::make_unique<RotateUndoAction>(
                this->sourcePage, &this->selected, snappedBounds.x + snappedBounds.width / 2,
                snappedBounds.y + snappedBounds.height / 2, rotation - this->lastRotation));
        this->rotation = 0;             // reset rotation for next usage
        this->lastRotation = rotation;  // undo one rotation at a time.
    }
    if (scale) {
        // The coordinates of the center of the scaling operation. They depend on the scaling operation performed
        double px = this->lastSnappedBounds.x;
        double py = this->lastSnappedBounds.y;

        switch (type) {
            case CURSOR_SELECTION_TOP_LEFT:
                [[fallthrough]];
            case CURSOR_SELECTION_BOTTOM_LEFT:
                [[fallthrough]];
            case CURSOR_SELECTION_LEFT:
                px += this->lastSnappedBounds.width;
                break;
            default:
                break;
        }

        switch (type) {
            case CURSOR_SELECTION_TOP_LEFT:
                [[fallthrough]];
            case CURSOR_SELECTION_TOP_RIGHT:
                [[fallthrough]];
            case CURSOR_SELECTION_TOP:
                py += this->lastSnappedBounds.height;
                break;
            default:
                break;
        }
        // now px and py are the center of the scaling in the rotated coordinate system. We need to rotate them
        double cx = this->lastSnappedBounds.x + this->lastSnappedBounds.width / 2;
        double cy = this->lastSnappedBounds.y + this->lastSnappedBounds.height / 2;
        cairo_matrix_t rotMatrix;
        cairo_matrix_init_identity(&rotMatrix);
        cairo_matrix_translate(&rotMatrix, cx, cy);
        cairo_matrix_rotate(&rotMatrix, this->lastRotation);
        cairo_matrix_translate(&rotMatrix, -cx, -cy);
        cairo_matrix_transform_point(&rotMatrix, &px, &py);

        primaryActions.push_back(std::make_unique<ScaleUndoAction>(this->sourcePage, &this->selected, px, py, fx, fy,
                                                                   this->lastRotation, restoreLineWidth));
        // Drop any pre-resize bitmap so post-release paints never stretch a stale raster buffer.
        this->rescaleId.cancel();
        this->deleteViewBuffer();
    }

    if (!primaryActions.empty()) {
        // Release rule (b): moving, scaling, or rotating a linear shape unbinds any end attached to a shape outside
        // the selection. Arrows selected together with their target stay bound and move rigidly.
        std::unordered_set<ShapeId> selectedTargetIds;
        for (const Element* e: this->selected) {
            if (e) {
                if (const auto geom = xoj::shape::bindTargetGeometry(*e)) {
                    selectedTargetIds.insert(geom->id);
                }
            }
        }
        auto bindingUndo =
                std::make_unique<ShapeBindingUndoAction>(targetPage ? targetPage : this->sourcePage, std::string());
        for (Element* e: this->selected) {
            if (!e || e->getType() != ELEMENT_SHAPE) {
                continue;
            }
            auto* s = static_cast<Shape*>(e);
            if (s->isClosed()) {
                continue;
            }
            const ShapeBinding beforeStart = s->getBinding(ShapeEnd::Start);
            const ShapeBinding beforeEnd = s->getBinding(ShapeEnd::End);
            const bool unbindStart = beforeStart.target != 0 && !selectedTargetIds.contains(beforeStart.target);
            const bool unbindEnd = beforeEnd.target != 0 && !selectedTargetIds.contains(beforeEnd.target);
            if (!unbindStart && !unbindEnd) {
                continue;
            }
            const ShapeBinding afterStart = unbindStart ? ShapeBinding{} : beforeStart;
            const ShapeBinding afterEnd = unbindEnd ? ShapeBinding{} : beforeEnd;
            s->setBinding(ShapeEnd::Start, afterStart);
            s->setBinding(ShapeEnd::End, afterEnd);
            bindingUndo->add(s, {beforeStart, beforeEnd}, {afterStart, afterEnd});
        }

        if (!bindingUndo->empty()) {
            auto group = std::make_unique<GroupUndoAction>();
            // Primary action(s) first so GroupUndoAction::getText() preserves Move/Scale/Rotate.
            for (auto& act: primaryActions) {
                group->addAction(std::move(act));
            }
            group->addAction(std::move(bindingUndo));
            undo->addUndoAction(std::move(group));
        } else {
            for (auto& act: primaryActions) {
                undo->addUndoAction(std::move(act));
            }
        }
    }

    this->lastBounds = bounds;
    this->lastSnappedBounds = snappedBounds;

    this->sourceLayer = layer;
    this->sourcePage = targetPage;
}

void EditSelectionContents::paintTransformedClones(cairo_t* cr, double x, double y, double fx, double fy,
                                                   double zoom) const {
    SelectionTransform t;
    t.mx = x - this->originalBounds.x;
    t.my = y - this->originalBounds.y;
    t.scale = true;
    t.sx0 = x;
    t.sy0 = y;
    t.fx = fx;
    t.fy = fy;
    t.rotate = false;  // cr already has the rotation transform applied by EditSelection::paint
    t.restoreLineWidth = this->restoreLineWidth;

    struct PreviewContainer final: ElementContainer {
        std::vector<ElementPtr> owned;
        void forEachElement(std::function<void(const Element*)> f) const override {
            for (const auto& el: owned) {
                f(el.get());
            }
        }
    } preview;
    preview.owned.reserve(this->insertionOrder.size());
    std::unordered_map<const void*, const void*> origToClone;
    origToClone.reserve(this->insertionOrder.size());
    for (const auto& [e, _]: this->insertionOrder) {
        auto clone = e->clone();
        t.apply(*clone);
        origToClone.emplace(e.get(), clone.get());
        preview.owned.push_back(std::move(clone));
    }

    cairo_save(cr);
    cairo_scale(cr, zoom, zoom);
    std::vector<xoj::view::MediaRenderOverride> mediaOverrides;
    if (this->xournal) {
        if (auto* mc = this->xournal->getMediaAnimationController()) {
            mediaOverrides = mc->snapshotSelectionOverrides(this->selected);
            for (auto& ov: mediaOverrides) {
                if (auto it = origToClone.find(ov.element); it != origToClone.end()) {
                    ov.element = it->second;
                }
            }
        }
    }
    auto ctx = xoj::view::Context::createDefault(cr);
    ctx.mediaOverrides = mediaOverrides.empty() ? nullptr : &mediaOverrides;
    xoj::view::ElementContainerView view(&preview);
    view.draw(ctx);
    cairo_restore(cr);
}

/**
 * paints the selection
 */
void EditSelectionContents::paint(cairo_t* cr, double x, double y, double rotation, double width, double height,
                                  double zoom, bool isResizing, const xoj::view::DeviceGrid& grid) {
    if (this->originalBounds.width == 0.0 || this->originalBounds.height == 0.0) {
        return;
    }
    double fx = width / this->originalBounds.width;
    double fy = height / this->originalBounds.height;
    if (!std::isfinite(fx) || !std::isfinite(fy) || fx == 0.0 || fy == 0.0) {
        return;
    }

    if (this->relativeX == UNSET_RELATIVE) {
        this->relativeX = x;
        this->relativeY = y;
    }

    if (std::abs(rotation) > std::numeric_limits<double>::epsilon()) {
        this->rotation = rotation;
    }

    // For scaled selections containing shapes (within PREVIEW_VECTOR_LIMIT), draw transformed clones during active
    // resize drags and bake them into crBuffer after release so strokes, corners, arrowheads, and re-wrapped labels
    // never stretch.
    const bool isScaled = (width != this->originalBounds.width || height != this->originalBounds.height);
    const bool hasShape = std::any_of(this->selected.begin(), this->selected.end(),
                                      [](const Element* e) { return e->getType() == ELEMENT_SHAPE; });
    const bool useVectorShapes = isScaled && hasShape && this->selected.size() <= PREVIEW_VECTOR_LIMIT;
    if (isResizing && useVectorShapes) {
        this->rescaleId.cancel();
        this->deleteViewBuffer();
        this->paintTransformedClones(cr, x, y, fx, fy, zoom);
        return;
    }

    const int wTarget = std::max(1, static_cast<int>(std::abs(width) * zoom));
    const int hTarget = std::max(1, static_cast<int>(std::abs(height) * zoom));
    const bool mirrorX = fx < 0;
    const bool mirrorY = fy < 0;

    if (this->crBuffer != nullptr && this->bufferScale != grid.scale) {
        this->deleteViewBuffer();  // e.g. the window moved to another monitor
    }

    if (this->crBuffer == nullptr) {
        // A buffer of a large selection at a high zoom gets coarser rather than larger
        const double area = static_cast<double>(wTarget) * hTarget;
        const double finest =
                std::min(std::sqrt(MAX_BUFFER_PIXELS / area), MAX_BUFFER_SIDE / std::max(wTarget, hTarget));
        const double pixelScale = std::clamp(finest, 1.0, std::max(1.0, grid.scale));
        this->crBuffer = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, ceil_cast<int>(wTarget * pixelScale),
                                                    ceil_cast<int>(hTarget * pixelScale));
        cairo_surface_set_device_scale(this->crBuffer, pixelScale, pixelScale);
        this->bufferWidth = wTarget;
        this->bufferHeight = hTarget;
        this->bufferScale = grid.scale;
        this->bufferMirroredX = mirrorX;
        this->bufferMirroredY = mirrorY;
        cairo_t* cr2 = cairo_create(this->crBuffer);

        if (useVectorShapes) {
            const int originX = static_cast<int>(std::min(x, x + width) * zoom);
            const int originY = static_cast<int>(std::min(y, y + height) * zoom);
            cairo_translate(cr2, -originX, -originY);
            this->paintTransformedClones(cr2, x, y, fx, fy, zoom);
        } else {
            int dx = static_cast<int>(this->relativeX * zoom);
            int dy = static_cast<int>(this->relativeY * zoom);

            cairo_translate(cr2, mirrorX ? -width * zoom : 0, mirrorY ? -height * zoom : 0);
            cairo_scale(cr2, fx, fy);
            cairo_translate(cr2, -dx, -dy);
            cairo_scale(cr2, zoom, zoom);

            std::vector<xoj::view::MediaRenderOverride> mediaOverrides;
            if (this->xournal) {
                if (auto* mc = this->xournal->getMediaAnimationController()) {
                    mediaOverrides = mc->snapshotSelectionOverrides(this->selected);
                }
            }
            auto ctx = xoj::view::Context::createDefault(cr2);
            ctx.mediaOverrides = mediaOverrides.empty() ? nullptr : &mediaOverrides;
            xoj::view::ElementContainerView view(this);
            view.draw(ctx);
        }

        cairo_destroy(cr2);
    }

    cairo_save(cr);

    if (cairo_surface_status(this->crBuffer) != CAIRO_STATUS_SUCCESS) {
        cairo_restore(cr);
        return;
    }

    double sx = static_cast<double>(wTarget) / this->bufferWidth;
    double sy = static_cast<double>(hTarget) / this->bufferHeight;

    // crBuffer is rasterized unrotated (cr itself carries any rotation transform), so rotation does not invalidate it.
    if (wTarget != this->bufferWidth || hTarget != this->bufferHeight || mirrorX != this->bufferMirroredX ||
        mirrorY != this->bufferMirroredY) {
        if (!this->rescaleId) {
            this->rescaleId = g_idle_add(xoj::util::wrap_v<repaintSelection>, this);
        }
        cairo_scale(cr, sx, sy);
    }

    double dx = static_cast<int>(std::min(x, x + width) * zoom / sx);
    double dy = static_cast<int>(std::min(y, y + height) * zoom / sy);

    // Start on a device pixel, or the buffer is resampled at a fractional scale
    cairo_matrix_t matrix;
    cairo_get_matrix(cr, &matrix);
    if (matrix.xy == 0.0 && matrix.yx == 0.0) {
        cairo_user_to_device(cr, &dx, &dy);
        dx = xoj::view::snapToDevicePixel(dx, grid.scale, grid.offsetX);
        dy = xoj::view::snapToDevicePixel(dy, grid.scale, grid.offsetY);
        cairo_device_to_user(cr, &dx, &dy);
    }

    cairo_set_source_surface(cr, this->crBuffer, dx, dy);
    cairo_paint(cr);

    cairo_restore(cr);
}

void EditSelectionContents::serialize(ObjectOutputStream& out) const {
    out.writeObject("EditSelectionContents");

    out.writeDouble(this->originalBounds.x);
    out.writeDouble(this->originalBounds.y);
    out.writeDouble(this->originalBounds.width);
    out.writeDouble(this->originalBounds.height);

    out.writeDouble(this->lastSnappedBounds.x);
    out.writeDouble(this->lastSnappedBounds.y);
    out.writeDouble(this->lastSnappedBounds.width);
    out.writeDouble(this->lastSnappedBounds.height);

    out.writeDouble(this->rotation);

    out.writeDouble(this->relativeX);
    out.writeDouble(this->relativeY);

    out.endObject();
}

void EditSelectionContents::readSerialized(ObjectInputStream& in) {
    in.readObject("EditSelectionContents");

    double originalX = in.readDouble();
    double originalY = in.readDouble();
    double originalW = in.readDouble();
    double originalH = in.readDouble();
    this->originalBounds = Rectangle<double>{originalX, originalY, originalW, originalH};

    double snappedX = in.readDouble();
    double snappedY = in.readDouble();
    double snappedW = in.readDouble();
    double snappedH = in.readDouble();
    this->lastSnappedBounds = Rectangle<double>{snappedX, snappedY, snappedW, snappedH};

    this->rotation = in.readDouble();

    this->relativeX = in.readDouble();
    this->relativeY = in.readDouble();

    in.endObject();
}
