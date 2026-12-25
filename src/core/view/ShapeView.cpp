#include "ShapeView.h"

#include <cstddef>  // for size_t
#include <vector>   // for vector

#include <cairo.h>  // for cairo_t

#include "model/Shape.h"             // for Shape
#include "model/ShapeGeometry.h"     // for OutlinePath
#include "model/ShapeLabelLayout.h"  // for LINEAR_LABEL_GAP
#include "model/Text.h"              // for Text
#include "util/Color.h"              // for cairo_set_source_rgbi
#include "util/Rectangle.h"          // for Rectangle
#include "util/Util.h"               // for cairo_set_dash_from_vector

#include "BindHighlight.h"   // for expandOutline
#include "HiddenElements.h"  // for HiddenElements
#include "HoverHighlight.h"  // for ClosedShapeHoverHighlight, LinearShapeHoverHighlight
#include "TextView.h"        // for TextView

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

static void curvedBodyToCairo(cairo_t* cr, const std::vector<xoj::shape::P>& pts) {
    const auto segs = xoj::shape::catmullRomSegments(pts);
    if (segs.empty()) {
        return;
    }
    cairo_move_to(cr, segs.front().p0.x, segs.front().p0.y);
    for (const auto& seg: segs) {
        cairo_curve_to(cr, seg.c1.x, seg.c1.y, seg.c2.x, seg.c2.y, seg.p3.x, seg.p3.y);
    }
}

/// Clips to everything but `hole`, inside `outer`
static void clipAround(cairo_t* cr, const xoj::util::Rectangle<double>& outer,
                       const xoj::util::Rectangle<double>& hole) {
    cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
    cairo_rectangle(cr, outer.x, outer.y, outer.width, outer.height);
    cairo_rectangle(cr, hole.x, hole.y, hole.width, hole.height);
    cairo_clip(cr);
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

    // A linear shape's line stops short of its label
    const Text* label = s->getLabel();
    bool cutBody = false;
    xoj::util::Rectangle<double> bodyArea, labelHole;
    if (label && !s->isClosed()) {
        const auto& box = label->getBoundingBox();
        labelHole = xoj::util::Rectangle<double>(
                box.x - xoj::shape::LINEAR_LABEL_GAP, box.y - xoj::shape::LINEAR_LABEL_GAP,
                box.width + 2 * xoj::shape::LINEAR_LABEL_GAP, box.height + 2 * xoj::shape::LINEAR_LABEL_GAP);
        bodyArea = labelHole;
        for (const auto& p: outline->front().pts) {
            bodyArea.unite(xoj::util::Rectangle<double>(p.x, p.y, 0, 0));
        }
        const double margin = style.width + 2;
        bodyArea = xoj::util::Rectangle<double>(bodyArea.x - margin, bodyArea.y - margin, bodyArea.width + 2 * margin,
                                                bodyArea.height + 2 * margin);
        cutBody = true;
    }

    const bool drawCurvedBody = !s->isClosed() && style.pathMode == PathMode::Curved && s->getPoints().size() >= 3;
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
        const auto emitBody = [&]() {
            if (i == 0 && drawCurvedBody) {
                curvedBodyToCairo(cr, s->getPoints());
            } else {
                pathToCairo(cr, path);
            }
        };
        if (cutBody && i == 0) {
            cairo_save(cr);
            clipAround(cr, bodyArea, labelHole);  // consumes the current path: build the body afterwards
            emitBody();
            cairo_stroke(cr);
            cairo_restore(cr);
        } else {
            emitBody();
            cairo_stroke(cr);
        }
    }

    if (label && !(ctx.hidden && ctx.hidden->hidesTextOf(s))) {
        // The group above already carries the audio fade and the opacity
        auto labelCtx = ctx;
        labelCtx.fadeOutNonAudio = xoj::view::NORMAL_NON_AUDIO;
        TextView(label).draw(labelCtx);
    }

    if (translucent || hasOpacity) {
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, (translucent ? OPACITY_NO_AUDIO : 1.0) * style.opacity);
    }
    cairo_restore(cr);
}

std::unique_ptr<HoverHighlight> ShapeView::createHoverHighlight(const Shape& s) {
    const ShapeStyle& style = s.getStyle();
    if (style.opacity <= 0.0) {
        return nullptr;
    }
    const auto outline = s.getOutline();
    if (!outline || outline->empty() || outline->front().pts.empty()) {
        return nullptr;
    }
    const auto& body = outline->front();
    if (s.isClosed()) {
        if (body.pts.size() < 3) {
            return nullptr;
        }
        const double gap = style.width / 2.0 + 2.0;
        return std::make_unique<ClosedShapeHoverHighlight>(expandOutline(body, gap));
    }
    return std::make_unique<LinearShapeHoverHighlight>(body.pts, body.pts.front(), body.pts.back(), style.width);
}
