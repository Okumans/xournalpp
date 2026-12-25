#include "TextHighlight.h"

#include <algorithm>  // for max, min, find_if
#include <utility>    // for pair
#include <vector>     // for vector

#include "model/TextHighlightAttribute.h"  // for highlightColorOf
#include "util/Color.h"                    // for Color, cairo_set_source_rgbi
#include "util/raii/CairoWrappers.h"       // for CairoSaveGuard

namespace {
struct ByteRange {
    int start;
    int end;
};

struct Highlight {
    Color color;
    std::vector<ByteRange> ranges;
};

/// The ranges of each color
std::vector<Highlight> highlightsOf(PangoLayout* layout) {
    std::vector<Highlight> highlights;
    PangoAttrList* attributes = pango_layout_get_attributes(layout);
    if (!attributes) {
        return highlights;
    }
    GSList* list = pango_attr_list_get_attributes(attributes);
    for (GSList* item = list; item; item = item->next) {
        auto* attribute = static_cast<PangoAttribute*>(item->data);
        if (const auto color = xoj::text::highlightColorOf(attribute)) {
            auto it = std::find_if(highlights.begin(), highlights.end(),
                                   [&](const Highlight& h) { return h.color == *color; });
            if (it == highlights.end()) {
                it = highlights.insert(it, Highlight{*color, {}});
            }
            // The end of an attribute may be G_MAXUINT
            constexpr guint MAX = G_MAXINT;
            it->ranges.push_back({static_cast<int>(std::min(attribute->start_index, MAX)),
                                  static_cast<int>(std::min(attribute->end_index, MAX))});
        }
        pango_attribute_destroy(attribute);
    }
    g_slist_free(list);
    return highlights;
}

/// Adds the boxes of the range within the current line. A range has several in text of mixed directions.
void addBoxes(cairo_t* cr, PangoLayoutIter* iter, const ByteRange& range) {
    PangoLayoutLine* line = pango_layout_iter_get_line_readonly(iter);
    // Not beyond the line: Pango would extend the box to the edges of the layout
    const int start = std::max(range.start, line->start_index);
    const int end = std::min(range.end, line->start_index + line->length);
    if (start >= end) {
        return;
    }
    // The height of the line, whatever fonts are in it
    PangoRectangle box;
    pango_layout_iter_get_line_extents(iter, nullptr, &box);
    int* xs = nullptr;
    int count = 0;
    pango_layout_line_get_x_ranges(line, start, end, &xs, &count);
    for (int i = 0; i < count; ++i) {
        const int left = xs[2 * i];
        const int right = xs[2 * i + 1];
        cairo_rectangle(cr, pango_units_to_double(left), pango_units_to_double(box.y),
                        pango_units_to_double(right - left), pango_units_to_double(box.height));
    }
    g_free(xs);
}
}  // namespace

void xoj::view::drawTextHighlights(cairo_t* cr, PangoLayout* layout, double opacity) {
    const auto highlights = highlightsOf(layout);
    if (highlights.empty()) {
        return;
    }
    xoj::util::CairoSaveGuard guard(cr);
    // The text itself may be drawn with SOURCE: a translucent highlight would erase what lies below it
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_set_fill_rule(cr, CAIRO_FILL_RULE_WINDING);
    for (const auto& highlight: highlights) {
        // One path for a color: boxes that touch leave no seam
        cairo_new_path(cr);
        PangoLayoutIter* iter = pango_layout_get_iter(layout);
        do {
            for (const auto& range: highlight.ranges) {
                addBoxes(cr, iter, range);
            }
        } while (pango_layout_iter_next_line(iter));
        pango_layout_iter_free(iter);
        Util::cairo_set_source_rgbi(cr, highlight.color, opacity * highlight.color.alpha / 255.0);
        cairo_fill(cr);
    }
}
