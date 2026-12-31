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

#include "control/Control.h"                        // for Control
#include "control/settings/Settings.h"              // for Settings
#include "control/stylebar/StyleEditProperties.h"   // for StyleEditProperties
#include "control/tools/CursorSelectionType.h"      // for CURSOR_SELECTION_TO...
#include "control/tools/SelectionTransform.h"       // for SelectionTransform
#include "gui/MediaAnimationController.h"           // for MediaAnimationController
#include "gui/PageView.h"                           // for XojPageView
#include "gui/XournalView.h"                        // for XournalView
#include "model/Document.h"                         // for Document
#include "model/DocumentWrite.h"                    // for DocumentWrite
#include "model/Element.h"                          // for Element, Element::I...
#include "model/Layer.h"                            // for Layer
#include "model/LineStyle.h"                        // for LineStyle
#include "model/Shape.h"                            // for Shape
#include "model/ShapeBinding.h"                     // for bindTargetGeometry
#include "model/ShapeIds.h"                         // for remapIds
#include "model/Stroke.h"                           // for Stroke, StrokeTool...
#include "model/Text.h"                             // for Text
#include "model/XojPage.h"                          // for XojPage
#include "model/kinds/ElementKind.h"                // for PropertyLookup, kindOf
#include "undo/BoundArrows.h"                       // for ChangeInPlace
#include "undo/EditRecorder.h"                      // for EditRecorder
#include "undo/GeometryUndoAction.h"                // for GeometryUndoAction
#include "undo/GroupUndoAction.h"                   // for GroupUndoAction
#include "undo/LinkUndoAction.h"                    // for LinkUndoAction
#include "undo/MoveUndoAction.h"                    // for MoveUndoAction
#include "undo/PropertyUndoAction.h"                // for PropertyUndoAction
#include "undo/ShapeBindingUndoAction.h"            // for ShapeBindingUndoAction
#include "undo/ShapeLabelUndoAction.h"              // for ShapeLabelUndoAction
#include "util/Assert.h"                            // for xoj_assert
#include "util/glib_casts.h"                        // for wrap_v
#include "util/i18n.h"                              // for _
#include "util/safe_casts.h"                        // for as_signed, ceil_cast, floor_cast
#include "util/serializing/InputStreamException.h"  // for InputStreamException
#include "util/serializing/ObjectInputStream.h"     // for ObjectInputStream
#include "util/serializing/ObjectOutputStream.h"    // for ObjectOutputStream
#include "view/ElementContainerView.h"              // for ElementContainerView
#include "view/ElementPainter.h"                    // for findPainter
#include "view/View.h"                              // for Context

class XojFont;

using std::vector;
using xoj::util::Rectangle;

EditSelectionContents::EditSelectionContents(Rectangle<double> bounds, Rectangle<double> snappedBounds,
                                             const PageRef& sourcePage, Layer* sourceLayer, XojPageView* sourceView):
        originalBounds(bounds),
        frame{bounds, snappedBounds},
        baseBounds(bounds),
        sourcePage(sourcePage),
        sourceLayer(sourceLayer),
        sourceView(sourceView),
        xournal(sourceView ? sourceView->getXournal() : nullptr) {
    if (this->sourceLayer) {
        this->sourceLayer->addWatcher(this);
    }
    if (this->xournal) {
        this->restoreLineWidth = this->xournal->getControl()->getSettings()->getRestoreLineWidthEnabled();
    }
}

EditSelectionContents::~EditSelectionContents() {
    setLayer(nullptr);
    this->rescaleId.cancel();
    deleteViewBuffer();
}

/// The document of the selection, locked for changing its elements: others read them on the layer. The arrows bound to
/// them follow. There is no document in tests of the contents alone.
class EditSelectionContents::Lock {
public:
    Lock(XournalView* xournal, const PageRef& page) {
        if (xournal) {
            this->change.emplace(*xournal->getControl()->getDocument(), page);
        }
    }

private:
    std::optional<xoj::undo::ChangeInPlace> change;
};

void EditSelectionContents::setLayer(Layer* layer) {
    if (this->sourceLayer) {
        this->sourceLayer->removeWatcher(this);
    }
    this->sourceLayer = layer;
    if (layer) {
        layer->addWatcher(this);
    }
}

void EditSelectionContents::setElements(const std::vector<SelectedElement>& elements) {
    this->selected.clear();
    this->homes.clear();
    this->selected.reserve(elements.size());
    this->homes.reserve(elements.size());
    for (const auto& [e, home]: elements) {
        this->selected.push_back(e);
        this->homes.push_back(home);
    }
    this->hidden.reset();
    if (!elements.empty()) {
        this->hidden = std::make_shared<const xoj::view::HiddenElements>(
                xoj::view::HiddenElements::Set(this->selected.begin(), this->selected.end()),
                xoj::view::HiddenElements::Set());
    }
}

auto EditSelectionContents::getSelectedElements() const -> std::vector<SelectedElement> {
    std::vector<SelectedElement> elements;
    elements.reserve(this->selected.size());
    for (size_t i = 0; i < this->selected.size(); ++i) {
        elements.push_back({this->selected[i], this->homes[i]});
    }
    return elements;
}

auto EditSelectionContents::getHomes() const -> InsertionOrderRef {
    InsertionOrderRef places;
    places.reserve(this->selected.size());
    for (size_t i = 0; i < this->selected.size(); ++i) {
        places.emplace_back(this->selected[i], this->homes[i]);
    }
    return places;
}

void EditSelectionContents::elementsLeave(std::span<const Element* const> elements) {
    if (!this->hidden ||
        std::none_of(elements.begin(), elements.end(), [this](const Element* e) { return this->hidden->hides(e); })) {
        return;
    }
    this->areaOfGone = getArea();
    dropElements();
    if (this->onElementsGone) {
        this->onElementsGone();
    }
}

void EditSelectionContents::layerGoes() {
    this->sourceLayer = nullptr;
    this->areaOfGone = getArea();
    dropElements();
    if (this->onElementsGone) {
        this->onElementsGone();
    }
}

void EditSelectionContents::dropElements() {
    setElements({});
    this->shownInstead = nullptr;
    this->remembered.clear();
    this->baseBounds = this->frame.bounds;
    this->deleteViewBuffer();
}

auto EditSelectionContents::getArea() const -> Range {
    Range area = this->areaOfGone;
    for (const Element* e: this->selected) {
        area = area.unite(Range(e->getBoundingBox()));
    }
    return area;
}

void EditSelectionContents::takeElementsOff(EditRecorder& edit) {
    if (this->selected.empty()) {
        return;
    }
    this->areaOfGone = getArea();
    const std::vector<const Element*> elements(this->selected.begin(), this->selected.end());
    dropElements();  // First: this is no news to it then
    edit.remove(this->sourcePage, *this->sourceLayer, elements);
}

void EditSelectionContents::arrange(EditRecorder& edit, const std::function<void(InsertionOrderRef&)>& newPlaces) {
    if (this->selected.empty()) {
        return;
    }
    std::vector<SelectedElement> elements;
    InsertionOrderRef places;
    Element::Index pos = 0;
    for (const auto& e: this->sourceLayer->getElements()) {
        if (this->hidden->hides(e.get())) {
            places.emplace_back(e.get(), pos);
            elements.push_back({e.get(), pos});
        }
        ++pos;
    }
    newPlaces(places);
    for (size_t i = 0; i < elements.size(); ++i) {
        elements[i].home = places[i].pos;
    }
    setElements(elements);
    moveElementsToLayer(edit, this->sourcePage, this->sourceLayer);
}

void EditSelectionContents::moveElementsToLayer(EditRecorder& edit, const PageRef& targetPage, Layer* target) {
    Layer* const from = this->sourceLayer;
    setLayer(nullptr);  // It knows
    edit.move(this->sourcePage, *from, targetPage, *target, getHomes());
    setLayer(target);
    // The homes give the order on the new layer
    auto elements = getSelectedElements();
    std::stable_sort(elements.begin(), elements.end(), [](const auto& a, const auto& b) { return a.home < b.home; });
    setElements(elements);
}

void EditSelectionContents::moveToLayer(EditRecorder& edit, Layer* target) {
    if (!this->selected.empty()) {
        moveElementsToLayer(edit, this->sourcePage, target);
    }
}

void EditSelectionContents::continueWithCopies(EditRecorder& edit) {
    if (this->selected.empty()) {
        return;
    }
    InsertionOrder owned;
    std::vector<SelectedElement> copies;
    std::unordered_map<const Element*, Remembered> ofCopies;
    owned.reserve(this->selected.size());
    copies.reserve(this->selected.size());
    for (size_t i = 0; i < this->selected.size(); ++i) {
        const Element* original = this->selected[i];
        auto copy = original->clone();
        copies.push_back({copy.get(), this->homes[i]});
        if (const auto it = this->remembered.find(original); it != this->remembered.end()) {
            ofCopies.emplace(copy.get(), std::move(it->second));
        }
        owned.emplace_back(std::move(copy), this->homes[i]);
    }
    // The copies stay next to the originals: they must not share their shape ids, and a copied arrow is bound to the
    // copied target, never to the original one
    std::vector<Element*> batch;
    batch.reserve(copies.size());
    for (const auto& c: copies) {
        batch.push_back(c.e);
    }
    xoj::shape::remapIds(batch);

    edit.insert(this->sourcePage, *this->sourceLayer, std::move(owned));
    this->remembered = std::move(ofCopies);
    setElements(copies);
}

void EditSelectionContents::setShownInstead(const Element* copy) {
    xoj_assert(!copy || this->selected.size() == 1);
    this->shownInstead = copy;
    this->deleteViewBuffer();
}

/**
 * Returns all containing elements of this selection
 */
auto EditSelectionContents::getElementsView() const -> xoj::util::PointerContainerView<std::vector<Element*>> {
    return this->selected;
}

void EditSelectionContents::forEachElement(std::function<void(const Element*)> f) const {
    for (auto const& e: this->selected) {
        f(this->shownInstead ? this->shownInstead : e);
    }
}

namespace {
/// Both as one action for the user, `first` done before `second`. Either may be missing
auto combineUndoActions(UndoActionPtr first, UndoActionPtr second) -> UndoActionPtr {
    if (!first) {
        return second;
    }
    if (!second) {
        return first;
    }
    auto group = std::make_unique<GroupUndoAction>();
    group->addAction(std::move(first));
    group->addAction(std::move(second));
    return group;
}
}  // namespace

void EditSelectionContents::repaintAfterChange() {
    this->deleteViewBuffer();
    if (this->xournal) {
        this->xournal->repaintSelection();
    }
}

template <class Change>
auto EditSelectionContents::changeElements(Change change) -> std::unique_ptr<PropertyUndoAction> {
    auto undo = std::make_unique<PropertyUndoAction>(this->sourcePage);
    {
        Lock lock(this->xournal, this->sourcePage);
        for (Element* e: this->selected) {
            change(*undo, *e);
        }
    }
    if (undo->empty()) {
        return nullptr;
    }
    repaintAfterChange();
    return undo;
}

auto EditSelectionContents::setProperty(std::string_view name, const xoj::kinds::PropertyValue& value)
        -> std::unique_ptr<PropertyUndoAction> {
    return changeElements([&, lookup = xoj::kinds::PropertyLookup(name)](PropertyUndoAction& undo, Element& e) mutable {
        if (const auto* p = lookup.in(e)) {
            undo.set(e, *p, value);
        }
    });
}

auto EditSelectionContents::setSize(double thicknessPen, double thicknessHighlighter, double thicknessEraser,
                                    double thicknessShape) -> UndoActionPtr {
    return changeElements([&, lookup = xoj::kinds::PropertyLookup(xoj::kinds::name::LINE_WIDTH)](
                                  PropertyUndoAction& undo, Element& e) mutable {
        if (const auto* p = lookup.in(e)) {
            const std::string_view tool = xoj::kinds::kindOf(e).styleTool(e);
            undo.set(e, *p,
                     tool == "highlighter" ? thicknessHighlighter :
                     tool == "eraser"      ? thicknessEraser :
                     tool == "shape"       ? thicknessShape :
                                             thicknessPen);
        }
    });
}

auto EditSelectionContents::setFill(int alphaPen, int alphaHighligther, int alphaShape) -> UndoActionPtr {
    namespace name = xoj::kinds::name;
    return changeElements(
            [&, fill = xoj::kinds::PropertyLookup(name::FILL),
             opacity = xoj::kinds::PropertyLookup(name::FILL_OPACITY)](PropertyUndoAction& undo, Element& e) mutable {
                using xoj::kinds::None;
                using xoj::kinds::PropertyValue;
                const std::string_view tool = xoj::kinds::kindOf(e).styleTool(e);
                const int alpha = tool == "highlighter" ? alphaHighligther : tool == "shape" ? alphaShape : alphaPen;
                if (const auto* p = fill.in(e)) {
                    // As the fill of a stroke: in the color of the line
                    Color c = e.getColor();
                    c.alpha = static_cast<uint8_t>(std::clamp(alpha, 0, 255));
                    undo.set(e, *p, alpha >= 0 ? PropertyValue(c) : PropertyValue(None{}));
                } else if (const auto* q = opacity.in(e)) {
                    undo.set(e, *q, alpha >= 0 ? PropertyValue(std::min(alpha, 255) / 255.0) : PropertyValue(None{}));
                }
            });
}

auto EditSelectionContents::setFont(const XojFont& font) -> UndoActionPtr {
    return setProperty(xoj::kinds::name::FONT, font);
}

auto EditSelectionContents::setLineStyle(LineStyle style) -> UndoActionPtr {
    return setProperty(xoj::kinds::name::LINE_STYLE, style);
}

auto EditSelectionContents::setColor(Color color) -> UndoActionPtr {
    auto undo = setProperty(xoj::kinds::name::COLOR, color);
    if (undo) {
        undo->setText(_("Change color"));
    }
    return undo;
}

auto EditSelectionContents::applyStyleEdit(const xoj::stylebar::StyleEdit& edit,
                                           const xoj::stylebar::StyleApplyContext& ctx) -> UndoActionPtr {
    xoj::stylebar::StyleEditProperties properties(edit, ctx);
    auto undo = changeElements([&](PropertyUndoAction& undo, Element& e) { properties.apply(e, undo); });
    if (undo) {
        undo->nameAfter("shape");
    }
    return undo;
}

auto EditSelectionContents::setLink(const LinkTargetPtr& target) -> UndoActionPtr {
    auto action = std::make_unique<LinkUndoAction>(this->sourcePage);
    std::optional<Lock> lock(std::in_place, this->xournal, this->sourcePage);
    for (Element* e: this->selected) {
        if (!sameTarget(e->getLink(), target)) {
            action->add(e, e->getLink(), target);
            e->setLink(target);
        }
    }
    lock.reset();
    if (action->empty()) {
        return nullptr;
    }
    repaintAfterChange();
    return action;
}

/**
 * Callback to redrawing the buffer asynchron
 */
auto EditSelectionContents::repaintSelection(EditSelectionContents* selection) -> bool {
    selection->rescaleId.consume();
    // delete the selection buffer, force a redraw
    selection->deleteViewBuffer();
    selection->xournal->repaintSelection();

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

namespace {
bool turnedBetween(const SelectionFrame& a, const SelectionFrame& b) {
    return std::abs(b.rotation - a.rotation) > std::numeric_limits<double>::epsilon();
}
bool resizedBetween(const SelectionFrame& a, const SelectionFrame& b) {
    return a.bounds.width != b.bounds.width || a.bounds.height != b.bounds.height;
}

}  // namespace

void EditSelectionContents::beginGesture() {
    const bool changed = std::any_of(this->selected.begin(), this->selected.end(), [this](const Element* e) {
        const auto it = this->remembered.find(e);
        return it != this->remembered.end() && !it->second.released->isOf(*e);
    });
    if (!changed) {
        return;
    }
    const auto lock = xournal ? std::optional<DocumentWrite>(*xournal->getControl()->getDocument()) : std::nullopt;
    this->remembered.clear();
    this->baseBounds = this->frame.bounds;
    if (this->frame.rotation != 0) {
        takeBase();
    }
}

auto EditSelectionContents::copyUpright(const Element& e) const -> ElementPtr {
    auto copy = e.clone();
    if (this->frame.rotation != 0) {
        const auto& box = this->frame.snapped;
        copy->rotate(box.x + box.width / 2, box.y + box.height / 2, -this->frame.rotation);
    }
    return copy;
}

void EditSelectionContents::takeBase() {
    const bool upright = this->frame.rotation == 0;
    for (const Element* e: this->selected) {
        auto released = e->rememberGeometry();
        auto base = upright ? released : copyUpright(*e)->rememberGeometry();
        this->remembered.insert_or_assign(e, Remembered{std::move(base), std::move(released)});
    }
}

auto EditSelectionContents::rememberElements() const -> std::vector<ElementGeometryPtr> {
    std::vector<ElementGeometryPtr> geometries;
    geometries.reserve(this->selected.size());
    std::transform(this->selected.begin(), this->selected.end(), std::back_inserter(geometries),
                   [](const Element* e) { return e->rememberGeometry(); });
    return geometries;
}

auto EditSelectionContents::transformFor(const SelectionFrame& now) const -> SelectionTransform {
    SelectionTransform t;
    const auto& bounds = now.bounds;
    t.mx = bounds.x - this->baseBounds.x;
    t.my = bounds.y - this->baseBounds.y;
    const bool hasNonZeroOrigin = this->baseBounds.width != 0.0 && this->baseBounds.height != 0.0;
    t.scale = hasNonZeroOrigin && (bounds.width != this->baseBounds.width || bounds.height != this->baseBounds.height);
    if (t.scale) {
        t.sx0 = bounds.x;
        t.sy0 = bounds.y;
        t.fx = bounds.width / this->baseBounds.width;
        t.fy = bounds.height / this->baseBounds.height;
    }
    t.rotate = std::abs(now.rotation) > std::numeric_limits<double>::epsilon();
    if (t.rotate) {
        t.rx = now.snapped.x + now.snapped.width / 2;
        t.ry = now.snapped.y + now.snapped.height / 2;
        t.angle = now.rotation;
    }
    t.restoreLineWidth = this->restoreLineWidth;
    return t;
}

auto EditSelectionContents::changeSinceRelease(const SelectionFrame& now) const -> xoj::util::Matrix {
    return now == this->frame ? xoj::util::Matrix() :
                                transformFor(now).matrix() * transformFor(this->frame).matrix().inverse();
}

auto EditSelectionContents::labelledShapesAtBase() const -> LabelledShapes {
    LabelledShapes result;
    for (const Element* e: this->selected) {
        if (e->getType() != ELEMENT_SHAPE) {
            continue;
        }
        const auto* shape = static_cast<const Shape*>(e);
        if (!shape->isClosed() || !shape->getLabel()) {
            continue;
        }
        if (const auto it = this->remembered.find(e); it != this->remembered.end()) {
            auto copy = e->clone();
            it->second.base->restore(*copy);
            shape = static_cast<const Shape*>(copy.get());
            result.copies.push_back(std::move(copy));
        }
        result.shapes.push_back(shape);
    }
    return result;
}

auto EditSelectionContents::copyAsShown(const Element& e, const SelectionFrame& now) const -> ElementPtr {
    auto copy = e.clone();
    if (now == this->frame) {
        return copy;
    }
    if (const auto it = this->remembered.find(&e); it != this->remembered.end()) {
        it->second.base->restore(*copy);
    }
    this->transformFor(now).apply(*copy);
    return copy;
}

void EditSelectionContents::moveElements(double dx, double dy) {
    for (Element* e: this->selected) {
        e->move(dx, dy);
    }
    for (auto& [e, geometry]: this->remembered) {
        geometry.released = e->rememberGeometry();
    }
}

void EditSelectionContents::transformElements(const SelectionFrame& now) {
    if (this->remembered.empty()) {
        takeBase();
    }
    const SelectionTransform t = this->transformFor(now);
    for (Element* e: this->selected) {
        Remembered& geometry = this->remembered.at(e);
        geometry.base->restore(*e);
        t.apply(*e);
        geometry.released = e->rememberGeometry();
    }
}

auto EditSelectionContents::unbindFromOthers(const PageRef& targetPage) -> UndoActionPtr {
    std::unordered_set<ShapeId> selectedTargetIds;
    for (const Element* e: this->selected) {
        if (const auto geom = xoj::shape::bindTargetGeometry(*e)) {
            selectedTargetIds.insert(geom->id);
        }
    }
    auto undo = std::make_unique<ShapeBindingUndoAction>(targetPage ? targetPage : this->sourcePage, std::string());
    for (Element* e: this->selected) {
        if (e->getType() != ELEMENT_SHAPE) {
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
        undo->add(s, {beforeStart, beforeEnd}, {afterStart, afterEnd});
    }
    return undo->empty() ? nullptr : std::move(undo);
}

auto EditSelectionContents::release(const SelectionFrame& now, CursorSelectionType type, Layer* layer,
                                    const PageRef& targetPage, XojPageView* targetView) -> UndoActionPtr {
    if (this->selected.empty()) {
        return nullptr;
    }
    // Only a move takes the elements elsewhere
    xoj_assert(type == CURSOR_SELECTION_MOVE || layer == this->sourceLayer);
    beginGesture();  // The keyboard has not done it

    const double dx = now.bounds.x - this->frame.bounds.x;
    const double dy = now.bounds.y - this->frame.bounds.y;
    const bool resized = resizedBetween(this->frame, now);
    UndoActionPtr step;
    UndoActionPtr unbound;
    std::optional<EditRecorder> edit;  // To another layer
    {
        std::optional<EditRecorder::Together> together;
        std::optional<Lock> lock;
        if (layer != this->sourceLayer) {
            xoj_assert(this->xournal);
            together.emplace(edit.emplace(*this->xournal->getControl()->getDocument()));
        } else {
            lock.emplace(this->xournal, targetPage);
        }
        if (resized || turnedBetween(this->frame, now)) {
            const auto before = rememberElements();
            // First, so that the base has no binding which putting it back would bring back
            unbound = unbindFromOthers(targetPage);
            transformElements(now);
            auto geometry = std::make_unique<GeometryUndoAction>(targetPage, resized ? _("Scale") : _("Rotation"));
            for (size_t i = 0; i < this->selected.size(); ++i) {
                Element* e = this->selected[i];
                geometry->add(e, before[i], this->remembered.at(e).released);
            }
            step = std::move(geometry);
            // The picture shows the elements stretched or turned
            this->rescaleId.cancel();
            this->deleteViewBuffer();
        } else {
            if (dx != 0 || dy != 0) {
                moveElements(dx, dy);
                // The picture still shows them where they were
                this->bufferMatrix = this->bufferMatrix * xoj::util::Matrix::TRANSLATION(-dx, -dy);
            }
            // Another layer or page is a move too, even to the very same coordinates
            if (type == CURSOR_SELECTION_MOVE &&
                (dx != 0 || dy != 0 || layer != this->sourceLayer || targetPage != this->sourcePage)) {
                unbound = unbindFromOthers(targetPage);
                if (edit) {
                    moveElementsToLayer(*edit, targetPage, layer);
                    edit->changesWholePage(this->sourcePage);
                    edit->changesWholePage(targetPage);
                }
                if (dx != 0 || dy != 0 || !edit) {
                    step = std::make_unique<MoveUndoAction>(targetPage, this->selected, dx, dy);
                }
            }
        }
        this->frame = now;
        if (this->remembered.empty()) {
            this->baseBounds = now.bounds;
        }
        this->sourcePage = targetPage;
        this->sourceView = targetView;
    }
    if (edit) {
        // The move first: a group is taken back from its end, and the recorder keeps the points of the arrows which
        // have followed as they are after the move
        step = combineUndoActions(std::move(step), edit->finish(_("Move")));
    }
    // (The first one names the group: Move, Scale or Rotation)
    return combineUndoActions(std::move(step), std::move(unbound));
}

void EditSelectionContents::acceptReroutes() {
    bool rerouted = false;
    for (const Element* e: this->selected) {
        if (e->getType() != ELEMENT_SHAPE) {
            continue;
        }
        const auto* s = static_cast<const Shape*>(e);
        if (s->isClosed() || (!s->getBinding(ShapeEnd::Start).target && !s->getBinding(ShapeEnd::End).target)) {
            continue;
        }
        rerouted = true;
        if (const auto it = this->remembered.find(e); it != this->remembered.end()) {
            it->second.released = e->rememberGeometry();
        }
    }
    if (rerouted) {
        this->deleteViewBuffer();
    }
}

void EditSelectionContents::resetFrame(const xoj::util::Rectangle<double>& bounds,
                                       const xoj::util::Rectangle<double>& snappedBounds) {
    if (!this->remembered.empty()) {
        const auto lock = xournal ? std::optional<DocumentWrite>(*xournal->getControl()->getDocument()) : std::nullopt;
        this->remembered.clear();
    }
    this->originalBounds = bounds;
    this->frame = {bounds, snappedBounds};
    this->baseBounds = bounds;
    this->deleteViewBuffer();
}

auto EditSelectionContents::getOriginalBounds() const -> Rectangle<double> {
    return Rectangle<double>{this->originalBounds};
}

namespace {
struct OwnedElements final: ElementContainer {
    std::vector<ElementPtr> owned;
    void forEachElement(std::function<void(const Element*)> f) const override {
        for (const auto& el: owned) {
            f(el.get());
        }
    }
};
}  // namespace

void EditSelectionContents::paintShownCopies(cairo_t* cr, double zoom, const SelectionFrame& now) const {
    OwnedElements preview;
    preview.owned.reserve(this->selected.size());
    std::unordered_map<const void*, const void*> origToClone;
    origToClone.reserve(this->selected.size());
    for (const Element* e: this->selected) {
        auto clone = copyAsShown(*e, now);
        origToClone.emplace(e, clone.get());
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
    ctx.highlighterOperator = this->sourcePage->getHighlighterOperator();
    ctx.mediaOverrides = mediaOverrides.empty() ? nullptr : &mediaOverrides;
    xoj::view::ElementContainerView view(&preview);
    view.draw(ctx);
    cairo_restore(cr);
}

void EditSelectionContents::renderBuffer(const xoj::util::Matrix& matrix, double zoom, const SelectionFrame& now,
                                         const xoj::view::DeviceGrid& grid) {
    const Range extent = now.extent();
    this->bufferMatrix = matrix;
    this->bufferZoom = zoom;
    this->bufferScale = grid.scale;
    this->bufferX = floor_cast<int>(extent.minX * zoom);
    this->bufferY = floor_cast<int>(extent.minY * zoom);
    const int width = std::max(1, ceil_cast<int>(extent.maxX * zoom) - this->bufferX);
    const int height = std::max(1, ceil_cast<int>(extent.maxY * zoom) - this->bufferY);

    // A buffer of a large selection at a high zoom gets coarser rather than larger
    const double area = static_cast<double>(width) * height;
    const double finest = std::min(std::sqrt(MAX_BUFFER_PIXELS / area), MAX_BUFFER_SIDE / std::max(width, height));
    const double pixelScale = std::clamp(finest, 1.0, std::max(1.0, grid.scale));
    this->crBuffer = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, ceil_cast<int>(width * pixelScale),
                                                ceil_cast<int>(height * pixelScale));
    cairo_surface_set_device_scale(this->crBuffer, pixelScale, pixelScale);

    cairo_t* cr = cairo_create(this->crBuffer);
    cairo_translate(cr, -this->bufferX, -this->bufferY);
    cairo_scale(cr, zoom, zoom);
    matrix.transformCairo(cr);
    std::vector<xoj::view::MediaRenderOverride> mediaOverrides;
    if (this->xournal) {
        if (auto* mc = this->xournal->getMediaAnimationController()) {
            mediaOverrides = mc->snapshotSelectionOverrides(this->selected);
        }
    }
    auto ctx = xoj::view::Context::createDefault(cr);
    ctx.highlighterOperator = this->sourcePage->getHighlighterOperator();
    ctx.mediaOverrides = mediaOverrides.empty() ? nullptr : &mediaOverrides;
    xoj::view::ElementContainerView view(this);
    view.draw(ctx);
    cairo_destroy(cr);
}

/**
 * paints the selection
 */
void EditSelectionContents::paint(cairo_t* cr, double zoom, const SelectionFrame& now, bool isResizing,
                                  const xoj::view::DeviceGrid& grid) {
    using xoj::util::Matrix;
    const Matrix pending = changeSinceRelease(now);
    const double determinant = pending.xx * pending.yy - pending.xy * pending.yx;
    if (!std::isfinite(determinant) || determinant == 0.0) {
        return;
    }

    // A resize never stretches the strokes, corners, arrow heads and labels of shapes: they are drawn as the release
    // will leave them. (Of too many, a stretched picture is shown until then.)
    const bool drawnAnew = std::any_of(this->selected.begin(), this->selected.end(), [](const Element* e) {
        const auto* painter = xoj::view::findPainter(*e);
        return painter && painter->drawnAnewWhenResized(*e);
    });
    if (isResizing && resizedBetween(this->frame, now) && drawnAnew && this->selected.size() <= PREVIEW_VECTOR_LIMIT) {
        this->rescaleId.cancel();
        this->deleteViewBuffer();
        this->paintShownCopies(cr, zoom, now);
        return;
    }

    if (this->crBuffer != nullptr && this->bufferScale != grid.scale) {
        this->deleteViewBuffer();  // e.g. the window moved to another monitor
    }
    if (this->crBuffer == nullptr) {
        renderBuffer(pending, zoom, now, grid);
    }
    if (cairo_surface_status(this->crBuffer) != CAIRO_STATUS_SUCCESS) {
        return;
    }

    // From the pixels of the picture to those of the page
    const Matrix placed = Matrix::SCALING(zoom, zoom) * pending * this->bufferMatrix.inverse() *
                          Matrix::SCALING(1 / this->bufferZoom, 1 / this->bufferZoom);
    constexpr double SAME = 1e-9;
    const auto isNear = [](double a, double b) { return std::abs(a - b) < SAME; };
    const bool onlyMoved = isNear(placed.xx, 1) && isNear(placed.yy, 1) && isNear(placed.xy, 0) && isNear(placed.yx, 0);
    const bool onlyTurned = isNear(placed.xx, placed.yy) && isNear(placed.xy, -placed.yx) &&
                            isNear(placed.xx * placed.xx + placed.yx * placed.yx, 1);
    if (!onlyTurned && !this->rescaleId) {
        this->rescaleId = g_idle_add(xoj::util::wrap_v<repaintSelection>, this);
    }

    cairo_save(cr);
    double dx = this->bufferX;
    double dy = this->bufferY;
    if (onlyMoved) {
        dx += placed.shift.x;
        dy += placed.shift.y;
        // Start on a device pixel, or the buffer is resampled at a fractional scale
        cairo_matrix_t matrix;
        cairo_get_matrix(cr, &matrix);
        if (matrix.xy == 0.0 && matrix.yx == 0.0) {
            cairo_user_to_device(cr, &dx, &dy);
            dx = xoj::view::snapToDevicePixel(dx, grid.scale, grid.offsetX);
            dy = xoj::view::snapToDevicePixel(dy, grid.scale, grid.offsetY);
            cairo_device_to_user(cr, &dx, &dy);
        }
    } else {
        placed.transformCairo(cr);
    }
    cairo_set_source_surface(cr, this->crBuffer, dx, dy);
    cairo_paint(cr);
    cairo_restore(cr);
}

// The elements are written upright, each with copyUpright(), and the frame beside them: a reader turns them

void EditSelectionContents::serialize(ObjectOutputStream& out) const {
    out.writeObject("EditSelectionContents");

    const auto& [bounds, snapped, rotation] = this->frame;
    out.writeDouble(bounds.x);
    out.writeDouble(bounds.y);
    out.writeDouble(bounds.width);
    out.writeDouble(bounds.height);

    out.writeDouble(snapped.x);
    out.writeDouble(snapped.y);
    out.writeDouble(snapped.width);
    out.writeDouble(snapped.height);

    out.writeDouble(rotation);

    // Where older versions start to draw the elements
    out.writeDouble(bounds.x);
    out.writeDouble(bounds.y);

    out.endObject();
}

void EditSelectionContents::readSerialized(ObjectInputStream& in) {
    in.readObject("EditSelectionContents");

    const auto readRectangle = [&in] {
        const double x = in.readDouble();
        const double y = in.readDouble();
        const double w = in.readDouble();
        const double h = in.readDouble();
        if (!Point::isPlace(x, y) || !Point::isPlace(w, h)) {
            throw InputStreamException("A selection with a damaged position", __FILE__, __LINE__);
        }
        return Rectangle<double>{x, y, w, h};
    };
    this->originalBounds = readRectangle();
    // The elements come upright. EditSelection knows the frame they are to have.
    this->frame = {this->originalBounds, readRectangle()};
    this->baseBounds = this->originalBounds;

    in.readDouble();  // rotation, see EditSelection
    in.readDouble();
    in.readDouble();

    in.endObject();
}
