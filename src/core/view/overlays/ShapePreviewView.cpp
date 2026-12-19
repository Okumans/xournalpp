#include "ShapePreviewView.h"

#include "control/tools/ShapeToolHandler.h"  // for ShapeToolHandler
#include "model/Shape.h"                     // for Shape
#include "util/Range.h"                      // for Range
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
    if (const Shape* shape = this->toolHandler->getPreview()) {
        ShapeView(shape).draw(Context::createDefault(cr, this->parent->getDpiScaleFactor()));
    }
}

bool ShapePreviewView::isViewOf(const OverlayBase* overlay) const { return overlay == this->toolHandler; }

void ShapePreviewView::on(FlagDirtyRegionRequest, const Range& rg) { this->parent->flagDirtyRegion(rg); }

void ShapePreviewView::deleteOn(FinalizationRequest, const Range& rg) { this->parent->drawAndDeleteToolView(this, rg); }
