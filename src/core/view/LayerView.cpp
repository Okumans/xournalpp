#include "LayerView.h"

#include <cairo.h>  // for cairo_clip_extents, cairo_rectangle
#include <glib.h>   // for g_message

#include "model/Element.h"  // for Element
#include "model/Layer.h"    // for Layer

#include "DebugShowRepaintBounds.h"  // for IF_DEBUG_REPAINT
#include "HiddenElements.h"          // for HiddenElements
#include "LinkLook.h"                // for LinkLook, LinkMarks
#include "View.h"                    // for Context, ElementView

using namespace xoj::view;

LayerView::LayerView(const Layer* layer): layer(layer) {}

const Layer* LayerView::getLayer() const { return layer; }

namespace {
void drawLinked(const Element& e, const Context& ctx) {
    const auto& marks = *ctx.linkMarks;
    const auto looks = marks.looksOf(e, !(ctx.hidden && ctx.hidden->hidesTextOf(&e)));
    const auto paint = [&](bool behind) {
        for (const auto& look: looks) {
            if (look->restsBehind() == behind) {
                look->paint(ctx.cr, marks.zoom, marks.color, LinkState::Rest);
            }
        }
    };
    paint(true);
    ElementView::drawElement(&e, ctx);
    paint(false);
}
}  // namespace

void LayerView::draw(const Context& ctx) const {
    IF_DEBUG_REPAINT(int drawn = 0; int notDrawn = 0;);

    // Get the bounds of the mask, in page coordinates
    double minX;
    double maxX;
    double minY;
    double maxY;
    cairo_clip_extents(ctx.cr, &minX, &minY, &maxX, &maxY);

    const HiddenElements* const hidden = ctx.hidden;
    for (auto const& e: layer->getElementsView()) {
        if (hidden && hidden->hides(e)) {
            continue;
        }

        IF_DEBUG_REPAINT({
            auto cr = ctx.cr;
            cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
            cairo_set_source_rgb(cr, 0, 1, 0);
            cairo_set_line_width(cr, 1);
            cairo_rectangle(cr, e->getX(), e->getY(), e->getElementWidth(), e->getElementHeight());
            cairo_stroke(cr);
        });

        if (ctx.linkMarks && e->hasLinks()) {
            // The mark reaches out of the element
            const double extent = LinkLook::MAX_EXTENT_PX / ctx.linkMarks->zoom;
            if (e->intersectsArea(minX - extent, minY - extent, maxX - minX + 2 * extent, maxY - minY + 2 * extent)) {
                drawLinked(*e, ctx);
                IF_DEBUG_REPAINT(drawn++;);
            }
        } else if (e->intersectsArea(minX, minY, maxX - minX, maxY - minY)) {
            ElementView::drawElement(e, ctx);
            IF_DEBUG_REPAINT(drawn++;);
        }
        IF_DEBUG_REPAINT(else { notDrawn++; });
    }
    IF_DEBUG_REPAINT(g_message("DBG:LayerView::draw: draw %i / not draw %i", drawn, notDrawn););
}
