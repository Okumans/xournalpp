#include "VerticalToolHandler.h"

#include <algorithm>  // for max, min, minmax
#include <memory>     // for __shared_ptr_access
#include <mutex>
#include <shared_mutex>
#include <unordered_map>

#include <gdk/gdk.h>  // for GDK_KEY_Control_L

#include "control/Control.h"                       // for Control
#include "control/tools/SnapToGridInputHandler.h"  // for SnapToGridInputHan...
#include "gui/LegacyRedrawable.h"                  // for Redrawable
#include "gui/inputdevices/InputEvents.h"          // for KeyEvent
#include "gui/inputdevices/PositionInputData.h"    // for PositionInputData
#include "model/Document.h"                        // for Document
#include "model/Element.h"                         // for Element
#include "model/Layer.h"                           // for Layer
#include "model/XojPage.h"                         // for XojPage
#include "undo/MoveUndoAction.h"                   // for MoveUndoAction
#include "undo/UndoRedoHandler.h"                  // for UndoRedoHandler
#include "util/DispatchPool.h"
#include "view/overlays/VerticalToolView.h"

VerticalToolHandler::VerticalToolHandler(Control* control, const PageRef& page):
        InputHandler(control, page),
        snappingHandler(control->getSettings()),
        viewPool(std::make_shared<xoj::util::DispatchPool<xoj::view::VerticalToolView>>()) {
    snappingHandler.setPageRef(page);
    control->getDocument()->addElementHolder(this);
}

void VerticalToolHandler::onButtonPressEvent(const PositionInputData& pos, double zoom) {
    this->layer = this->page->getSelectedLayer();
    this->spacingSide = pos.isControlDown() ? Side::Above : Side::Below;
    double ySnapped = snappingHandler.snapVertically(pos.y / zoom, false);
    this->startY = ySnapped;
    this->endY = ySnapped;

    this->orderBefore.clear();
    {
        std::shared_lock<Document> lock(*control->getDocument());
        for (const Element* e: this->layer->getElementsView()) {
            this->orderBefore.push_back(e);
        }
    }

    this->adoptElements(this->spacingSide);
}

VerticalToolHandler::~VerticalToolHandler() { control->getDocument()->removeElementHolder(this); }

void VerticalToolHandler::adoptElements(const Side side) {
    this->spacingSide = side;

    auto* doc = this->control->getDocument();
    doc->lock();
    // Return current elements back to page
    this->returnElements();

    // Add new elements based on position
    for (const Element* e: this->layer->getElementsView().clone()) {
        const auto& box = e->getBoundingBox();
        if ((side == Side::Below && box.y >= this->startY) ||
            (side == Side::Above && box.y + box.height <= this->startY)) {
            this->elements.push_back(this->layer->removeElement(e).e);
        }
    }
    doc->unlock();

    Range rg = this->ownedElementsOriginalBoundingBox;
    this->ownedElementsOriginalBoundingBox = this->computeElementsBoundingBox();
    rg = rg.unite(this->ownedElementsOriginalBoundingBox);
    if (!rg.empty()) {
        this->page->fireRangeChanged(rg);
    }
}

bool VerticalToolHandler::onMotionNotifyEvent(const PositionInputData& pos, double zoom) {
    double ySnapped = snappingHandler.snapVertically(pos.y / zoom, false);
    if (this->endY != ySnapped) {
        this->endY = ySnapped;
        this->viewPool->dispatch(xoj::view::VerticalToolView::SET_VERTICAL_SHIFT_REQUEST, ySnapped);
    }
    return true;
}

void VerticalToolHandler::onButtonReleaseEvent(const PositionInputData&, double) { commit(); }

void VerticalToolHandler::onSequenceCancelEvent() { commit(); }

void VerticalToolHandler::commit() { control->getUndoRedoHandler()->addUndoAction(finalize()); }

bool VerticalToolHandler::onKeyPressEvent(const KeyEvent& event) {
    if ((event.keyval == GDK_KEY_Control_L || event.keyval == GDK_KEY_Control_R) && this->spacingSide == Side::Below) {
        this->adoptElements(Side::Above);
        this->viewPool->dispatch(xoj::view::VerticalToolView::SWITCH_DIRECTION_REQUEST);
        return true;
    }
    return false;
}

bool VerticalToolHandler::onKeyReleaseEvent(const KeyEvent& event) {
    if ((event.keyval == GDK_KEY_Control_L || event.keyval == GDK_KEY_Control_R) && this->spacingSide == Side::Above) {
        this->adoptElements(Side::Below);
        this->viewPool->dispatch(xoj::view::VerticalToolView::SWITCH_DIRECTION_REQUEST);
        return true;
    }
    return false;
}

auto VerticalToolHandler::depths() const -> std::unordered_map<const Element*, ptrdiff_t> {
    std::unordered_map<const Element*, Element::Index> result;
    for (size_t pos = 0; pos < this->orderBefore.size(); ++pos) {
        result.emplace(this->orderBefore[pos], static_cast<Element::Index>(pos));
    }
    return result;
}

auto VerticalToolHandler::copyHeldElements(const Layer* layer) const -> InsertionOrder {
    InsertionOrder copies;
    if (layer != this->layer) {
        return copies;
    }
    const auto depth = this->depths();
    for (auto const& e: this->elements) {
        copies.emplace_back(e->clone(), depth.at(e.get()));
    }
    return copies;
}

void VerticalToolHandler::returnElements() {
    const auto depthOf = this->depths();

    InsertionOrder places;
    places.reserve(this->elements.size());
    for (auto&& e: this->elements) {
        const Element::Index depth = depthOf.at(e.get());
        places.emplace_back(std::move(e), depth);
    }
    this->elements.clear();
    this->layer->insertElements(std::move(places));
}

auto VerticalToolHandler::refElements() const -> std::vector<Element*> {
    auto result = std::vector<Element*>(this->elements.size());
    std::transform(this->elements.begin(), this->elements.end(), result.begin(), [](auto const& e) { return e.get(); });
    return result;
}

void VerticalToolHandler::forEachElement(std::function<void(const Element*)> f) const {
    for (auto const& e: this->elements) {
        f(e.get());
    }
}

auto VerticalToolHandler::computeElementsBoundingBox() const -> Range {
    Range rg;
    for (auto const& e: this->elements) {
        rg = rg.unite(Range(e->getBoundingBox()));
    }
    return rg;
}

auto VerticalToolHandler::finalize() -> std::unique_ptr<MoveUndoAction> {

    // Erase the blue area indicating the shift
    this->viewPool->dispatchAndClear(xoj::view::VerticalToolView::FINALIZATION_REQUEST);

    if (this->elements.empty()) {
        return nullptr;
    }

    const double dY = this->endY - this->startY;
    auto undo = std::make_unique<MoveUndoAction>(this->layer, this->page, this->refElements(), 0, dY, this->layer,
                                                 this->page);

    {
        std::unique_lock<Document> lock(*this->control->getDocument());
        for (auto&& e: this->elements) {
            e->move(0, dY);
        }
        this->returnElements();
    }

    this->ownedElementsOriginalBoundingBox.translate(0, dY);
    page->fireRangeChanged(this->ownedElementsOriginalBoundingBox);

    return undo;
}

bool VerticalToolHandler::abandon() {
    this->viewPool->dispatchAndClear(xoj::view::VerticalToolView::FINALIZATION_REQUEST);
    {
        std::unique_lock<Document> lock(*this->control->getDocument());
        this->returnElements();
    }
    this->page->fireRangeChanged(this->ownedElementsOriginalBoundingBox);
    return true;
}

double VerticalToolHandler::getPageWidth() const { return page->getWidth(); }

auto VerticalToolHandler::createView(xoj::view::Repaintable* parent) const -> std::unique_ptr<xoj::view::OverlayView> {
    return std::make_unique<xoj::view::VerticalToolView>(this, parent, control->getZoomControl(),
                                                         control->getSettings());
}
