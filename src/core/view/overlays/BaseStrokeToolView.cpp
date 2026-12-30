#include "BaseStrokeToolView.h"

#include <algorithm>
#include <cmath>

#include <cairo.h>

#include "model/Stroke.h"
#include "util/Range.h"
#include "view/HighlighterLook.h"
#include "view/Mask.h"
#include "view/Repaintable.h"
#include "view/overlays/OverlayView.h"

using namespace xoj::view;

BaseStrokeToolView::BaseStrokeToolView(Repaintable* parent, const Stroke& stroke):
        ToolView(parent),
        cairoOp(stroke.getToolType() == StrokeTool::HIGHLIGHTER ?
                        highlighterInk(stroke.getColor(), parent->getHighlighterOperator()).op :
                        CAIRO_OPERATOR_OVER),
        strokeColor(strokeColorWithAlpha(stroke, parent->getHighlighterOperator())),
        lineStyle(stroke.getLineStyle()),
        strokeWidth(stroke.getWidth()) {}

BaseStrokeToolView::~BaseStrokeToolView() noexcept = default;

void BaseStrokeToolView::darkenOverlaps(cairo_t* cr, const Range& box,
                                        const std::function<void(cairo_t*)>& shape) const {
    // Only highlighters on a light page are multiplied
    if (this->cairoOp != CAIRO_OPERATOR_MULTIPLY || !this->marksPage) {
        return;
    }
    if (const XojPage* page = this->parent->getHighlightedPage()) {
        xoj::view::darkenOverlaps(cr, box, shape, highlightsToDarken(*page, this->strokeColor, box),
                                  SHOW_CURRENT_EDITING);
    }
}

Color BaseStrokeToolView::strokeColorWithAlpha(const Stroke& s, cairo_operator_t pageOperator) {
    Color c = s.getColor();
    if (s.getToolType() == StrokeTool::HIGHLIGHTER) {
        const double alpha = s.getFill() == -1 ? 120 : s.getFill();
        c.alpha = static_cast<uint8_t>(std::lround(alpha * highlighterInk(c, pageOperator).opacity));
    } else {
        c.alpha = 255U;
    }
    return c;
}

auto BaseStrokeToolView::createMask(cairo_t* tgtcr) const -> Mask {
    const double zoom = this->parent->getZoom();
    Range visibleRange = this->parent->getVisiblePart();

    if (!visibleRange.isValid()) {
        /*
         * The user might be drawing on a page that is not visible at all:
         * e.g. https://github.com/xournalpp/xournalpp/pull/4158#issuecomment-1385954494
         */
        return Mask();
    }

    // Add padding for stroke width and anti-aliasing fringes, and to avoid visual artefacts if scrolling right after
    // finishing a stroke touching the visible area's border
    visibleRange.addPadding(0.5 * this->strokeWidth + 2.0 / std::max(0.1, zoom));

    Mask mask = Mask::createForTarget(cairo_get_target(tgtcr), this->parent->getDpiScaleFactor(), visibleRange, zoom);
    cairo_t* cr = mask.get();

    cairo_set_source_rgba(cr, 1, 1, 1, 1);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    return mask;
}
