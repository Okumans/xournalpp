#include "LinkHighlightView.h"

#include "control/settings/Settings.h"
#include "control/tools/LinkHandler.h"
#include "model/Link.h"
#include "util/Range.h"
#include "util/Rectangle.h"
#include "util/raii/CairoWrappers.h"
#include "view/Repaintable.h"  // for Repaintable

using namespace xoj::view;

constexpr double LINE_WIDTH = 1.0;  // Should not exceed Link::PADDING

LinkHighlightView::LinkHighlightView(const LinkHandler* handler, Repaintable* parent, const Settings* settings):
        OverlayView(parent), handler(handler), settings(settings) {
    this->registerToPool(handler->getViewPool());
}

LinkHighlightView::~LinkHighlightView() { this->unregisterFromPool(); }

void LinkHighlightView::on(FlagDirtyRegionRequest, const Range& rg) { this->parent->flagDirtyRegion(rg); }

void LinkHighlightView::deleteOn(FinalizationRequest, const Range& rg) { this->parent->deleteOverlayView(this, rg); }

void LinkHighlightView::draw(cairo_t* cr) const {
    xoj::util::CairoSaveGuard saveGuard(cr);
    const Color color = settings->getCanvasColor(CanvasRole::LinkHighlight);
    for (const auto& optRect: {handler->getHighlightRect(), handler->getSelectRect()}) {
        if (optRect.has_value()) {
            auto rect = optRect.value();
            cairo_rectangle(cr, rect.x + LINE_WIDTH / 2, rect.y + LINE_WIDTH / 2, rect.width - LINE_WIDTH,
                            rect.height - LINE_WIDTH);
            Util::cairo_set_source_rgbi(cr, color, CanvasColors::fillAlpha(CanvasRole::LinkHighlight));
            cairo_fill_preserve(cr);
            Util::cairo_set_source_rgbi(cr, color);
            cairo_set_line_width(cr, LINE_WIDTH);
            cairo_stroke(cr);
        }
    }
}

Range LinkHighlightView::getOverlayBounds() const {
    Range rg;
    for (const auto& rect: {handler->getHighlightRect(), handler->getSelectRect()}) {
        if (rect.has_value()) {
            rg = rg.unite(Range(rect.value()));  // The border is inside
        }
    }
    return rg;
}

bool LinkHighlightView::isViewOf(const OverlayBase* overlay) const { return overlay == this->handler; }
