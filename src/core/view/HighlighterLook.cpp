#include "HighlighterLook.h"

#include <algorithm>
#include <cmath>

#include "model/Element.h"
#include "model/Layer.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "util/raii/CairoWrappers.h"

#include "StrokeView.h"

using namespace xoj::view;

namespace {
/// Black laid over an overlap of two colors on a light page
constexpr double OVERLAP_BLACK = 0.12;

/*
 * A highlighter with all channels this light changes next to nothing on white paper, multiplied: it takes no part in
 * the rule, or it would be seen by what another one does over it.
 */
constexpr int INVISIBLE_ON_LIGHT = 250;

/*
 * On a dark page, colors darker than this darken. A step and no smooth passage: a passage from darkening to lightening
 * would leave one grey in between which does nothing on a white highlight.
 */
constexpr double DARK_INK_LIMIT = 0.42;
/// Dark ink is normally mixed, weaker than highlighters are otherwise: white text below black keeps 70 % of its light
constexpr double DARK_INK_OPACITY = 0.6;

/// Between the brightness of the brightest channel, by which a saturated red or blue is light, and the luma, by which a
/// navy blue is dark
double brightness(Color c) { return (std::max({c.red, c.green, c.blue}) / 255.0 + c.getRelativeLuminance()) / 2; }

bool invisibleOnLight(Color c) { return std::min({c.red, c.green, c.blue}) >= INVISIBLE_ON_LIGHT; }

bool sameRgb(Color a, Color b) { return a.red == b.red && a.green == b.green && a.blue == b.blue; }

/// Widens `r` to the pixels it touches and one more, so that the edges of a clip to it are not seen
Range toPixels(cairo_t* cr, const Range& r) {
    double x1 = r.minX;
    double y1 = r.minY;
    double x2 = r.maxX;
    double y2 = r.maxY;
    cairo_user_to_device(cr, &x1, &y1);
    cairo_user_to_device(cr, &x2, &y2);
    x1 = std::floor(x1) - 1;
    y1 = std::floor(y1) - 1;
    x2 = std::ceil(x2) + 1;
    y2 = std::ceil(y2) + 1;
    cairo_device_to_user(cr, &x1, &y1);
    cairo_device_to_user(cr, &x2, &y2);
    Range out(x1, y1);
    out.addPoint(x2, y2);
    return out;
}
}  // namespace

auto xoj::view::highlighterInk(Color color, cairo_operator_t pageOperator) -> HighlighterInk {
    if (pageOperator == CAIRO_OPERATOR_SCREEN && brightness(color) < DARK_INK_LIMIT) {
        return {CAIRO_OPERATOR_OVER, DARK_INK_OPACITY};
    }
    return {pageOperator, 1.0};
}

void HighlightsDrawn::add(const Stroke* s) { this->strokes.push_back(s); }

auto HighlightsDrawn::toDarken(Color color, const Range& box) const -> std::vector<const Stroke*> {
    std::vector<const Stroke*> below;
    if (invisibleOnLight(color)) {
        return below;
    }
    for (const Stroke* s: this->strokes) {
        if (!sameRgb(s->getColor(), color) && !invisibleOnLight(s->getColor())) {
            const Range common = Range(s->getBoundingBox()).intersect(box);
            if (common.isValid() && !common.empty()) {
                below.push_back(s);
            }
        }
    }
    return below;
}

auto xoj::view::highlightsToDarken(const XojPage& page, Color color, const Range& box) -> std::vector<const Stroke*> {
    HighlightsDrawn all;
    for (const Layer* layer: page.getLayersView()) {
        if (!layer->isVisible()) {
            continue;
        }
        for (const Element* e: layer->getElementsView()) {
            if (e->getType() != ELEMENT_STROKE) {
                continue;
            }
            const auto* s = static_cast<const Stroke*>(e);
            if (s->getToolType() == StrokeTool::HIGHLIGHTER) {
                all.add(s);
            }
        }
    }
    return all.toDarken(color, box);
}

void xoj::view::darkenOverlaps(cairo_t* cr, const Range& box, const std::function<void(cairo_t*)>& shape,
                               const std::vector<const Stroke*>& below, EditionTreatment edition, double strength) {
    Range area;
    for (const Stroke* s: below) {
        const Range common = Range(s->getBoundingBox()).intersect(box);
        if (common.isValid() && !common.empty()) {
            area = area.unite(common);
        }
    }
    if (!area.isValid() || area.empty()) {
        return;
    }

    xoj::util::CairoSaveGuard saveGuard(cr);
    const Range clip = toPixels(cr, area);
    cairo_rectangle(cr, clip.minX, clip.minY, clip.getWidth(), clip.getHeight());
    cairo_clip(cr);
    double x1 = 0;
    double y1 = 0;
    double x2 = 0;
    double y2 = 0;
    cairo_clip_extents(cr, &x1, &y1, &x2, &y2);
    if (x1 >= x2 || y1 >= y2) {
        return;
    }

    // The groups are only as large as the clip. In a PDF they are forms used as soft masks
    cairo_push_group(cr);
    shape(cr);
    xoj::util::CairoPatternSPtr over(cairo_pop_group(cr), xoj::util::adopt);

    cairo_push_group(cr);
    for (const Stroke* s: below) {
        auto ctx = Context::createColorBlind(cr);
        ctx.showCurrentEdition = edition;
        StrokeView(s).draw(ctx);
    }
    xoj::util::CairoPatternSPtr under(cairo_pop_group(cr), xoj::util::adopt);

    cairo_push_group(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_set_source_rgba(cr, 0, 0, 0, OVERLAP_BLACK * strength);
    cairo_mask(cr, over.get());
    cairo_pop_group_to_source(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_mask(cr, under.get());
}
