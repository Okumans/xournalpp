#include "ShapeToolView.h"

#include <vector>

#include "control/tools/BaseShapeHandler.h"
#include "util/raii/CairoWrappers.h"
#include "view/Repaintable.h"
#include "view/StrokeViewHelper.h"

using namespace xoj::view;

ShapeToolView::ShapeToolView(const BaseShapeHandler* toolHandler, Repaintable* parent):
        BaseShapeOrSplineToolView(toolHandler, parent), toolHandler(toolHandler) {
    this->registerToPool(toolHandler->getViewPool());
}

ShapeToolView::~ShapeToolView() noexcept { this->unregisterFromPool(); }

void ShapeToolView::draw(cairo_t* cr) const {
    const auto& pts = this->toolHandler->getShape();

    if (pts.empty()) {
        // The input sequence has been cancelled. This view should soon be deleted
        return;
    }

    xoj::util::CairoSaveGuard saveGuard(cr);  // cairo_save

    cairo_t* effCr = this->prepareContext(cr);

    StrokeViewHelper::pathToCairo(effCr, pts);

    this->commitDrawing(cr);
}

Range ShapeToolView::getDrawnRange() const {
    Range rg;
    for (const auto& p: this->toolHandler->getShape()) {
        rg.addPoint(p.x, p.y);
    }
    if (rg.isValid()) {
        rg.addPadding(0.5 * this->strokeWidth + 2.0 / std::max(0.1, this->parent->getZoom()));
    }
    return rg;
}

bool ShapeToolView::isViewOf(const OverlayBase* overlay) const { return overlay == this->toolHandler; }

void ShapeToolView::on(ShapeToolView::FlagDirtyRegionRequest, const Range& rg) {
    maskWipeExtent = maskWipeExtent.unite(rg);
    this->parent->flagDirtyRegion(rg);
}

void ShapeToolView::deleteOn(ShapeToolView::FinalizationRequest, const Range& rg) {
    this->parent->drawAndDeleteToolView(this, rg);
}
