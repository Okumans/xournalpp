#include "ShapePreviewView.h"

#include "control/tools/ShapeToolHandler.h"  // for ShapeToolHandler
#include "model/Shape.h"                     // for Shape
#include "util/Range.h"                      // for Range
#include "view/BindHighlight.h"              // for paintBindHighlight
#include "view/Repaintable.h"                // for Repaintable
#include "view/ShapeView.h"                  // for ShapeView
#include "view/View.h"                       // for Context

using namespace xoj::view;

ShapePreviewView::ShapePreviewView(const ShapeToolHandler* handler, Repaintable* parent):
        ToolView(parent), toolHandler(handler) {
    this->registerToPool(handler->getViewPool());
}

ShapePreviewView::~ShapePreviewView() noexcept { this->unregisterFromPool(); }

void ShapePreviewView::draw(cairo_t* cr) const {
    this->drawWithoutDrawingAids(cr);
    const auto& highlights = this->toolHandler->getBindHighlights();
    if (highlights.empty()) {
        return;
    }
    const double zoom = this->parent->getZoom();
    const Color color = this->toolHandler->getBindHighlightColor();
    for (const auto& h: highlights) {
        xoj::view::paintBindHighlight(cr, h, zoom, color);
    }
}

void ShapePreviewView::drawWithoutDrawingAids(cairo_t* cr) const {
    if (const Shape* shape = this->toolHandler->getPreview()) {
        ShapeView(shape).draw(Context::createDefault(cr, CAIRO_OPERATOR_MULTIPLY, this->parent->getDpiScaleFactor()));
    }
}

Range ShapePreviewView::getDrawnRange() const {
    const Shape* shape = this->toolHandler->getPreview();
    if (shape == nullptr) {
        return {};
    }
    // The bounding box of a shape includes its line width, arrow heads and label
    Range rg(shape->getBoundingBox());
    rg.addPadding(2.0 / std::max(0.1, this->parent->getZoom()));
    return rg;
}

Range ShapePreviewView::getOverlayBounds() const {
    // The highlighted binding targets are drawn too, beside the shape
    Range rg = this->getDrawnRange();
    for (const auto& h: this->toolHandler->getBindHighlights()) {
        rg = rg.unite(h.bounds(this->parent->getZoom()));
    }
    return rg;
}

bool ShapePreviewView::isViewOf(const OverlayBase* overlay) const { return overlay == this->toolHandler; }

void ShapePreviewView::on(FlagDirtyRegionRequest, const Range& rg) { this->parent->flagDirtyRegion(rg); }

void ShapePreviewView::deleteOn(FinalizationRequest, const Range& rg) { this->parent->drawAndDeleteToolView(this, rg); }
