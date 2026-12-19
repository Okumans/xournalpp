#include "ShapeView.h"

#include <cstddef>  // for size_t
#include <vector>   // for vector

#include <cairo.h>  // for cairo_t

#include "model/Shape.h"          // for Shape
#include "model/ShapeGeometry.h"  // for OutlinePath
#include "util/Color.h"           // for cairo_set_source_rgbi
#include "util/Util.h"            // for cairo_set_dash_from_vector

using namespace xoj::view;

ShapeView::ShapeView(const Shape* s): s(s) {}

static void pathToCairo(cairo_t* cr, const xoj::shape::OutlinePath& path) {
    bool first = true;
    for (const auto& p: path.pts) {
        if (first) {
            cairo_move_to(cr, p.x, p.y);
            first = false;
        } else {
            cairo_line_to(cr, p.x, p.y);
        }
    }
    if (path.closed && !first) {
        cairo_close_path(cr);
    }
}

void ShapeView::draw(const Context& ctx) const {
    const auto outline = s->getOutline();
    if (!outline || outline->empty()) {
        return;
    }
    const ShapeStyle& style = s->getStyle();
    const bool translucent = ctx.fadeOutNonAudio && s->getAudioFilename().empty();

    cairo_t* cr = ctx.cr;
    cairo_save(cr);
    const bool hasOpacity = style.opacity < 1.0;
    // Group the whole shape so that overlapping outline and fill blend as one object
    if (translucent || hasOpacity) {
        cairo_push_group(cr);
    }

    // Colour-blind rendering paints white, the alpha values only
    const auto setColor = [&](Color color, double alpha) {
        if (ctx.noColor) {
            cairo_set_source_rgba(cr, 1, 1, 1, alpha);
        } else {
            Util::cairo_set_source_rgbi(cr, color, alpha);
        }
    };

    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_width(cr, style.width);

    // Fill of closed shapes, below the outline
    if (s->isClosed() && style.fill) {
        setColor(*style.fill, style.fill->alpha / 255.0);
        for (const auto& path: *outline) {
            if (path.fillable && path.closed) {
                pathToCairo(cr, path);
                cairo_fill(cr);
            }
        }
    }

    setColor(s->getColor(), 1.0);
    for (size_t i = 0; i < outline->size(); ++i) {
        const auto& path = (*outline)[i];
        if (path.pts.empty()) {
            continue;
        }
        // Arrow heads of linear shapes (paths after the body) are solid
        const bool isHead = !s->isClosed() && i > 0;
        if (isHead && path.fillable) {
            pathToCairo(cr, path);
            cairo_fill_preserve(cr);
            cairo_set_dash(cr, nullptr, 0, 0.0);
            cairo_stroke(cr);
            continue;
        }
        if (isHead) {
            cairo_set_dash(cr, nullptr, 0, 0.0);
        } else {
            Util::cairo_set_dash_from_vector(cr, style.lineStyle.getDashes(), 0.0);
        }
        pathToCairo(cr, path);
        cairo_stroke(cr);
    }

    if (translucent || hasOpacity) {
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, (translucent ? OPACITY_NO_AUDIO : 1.0) * style.opacity);
    }
    cairo_restore(cr);
}
