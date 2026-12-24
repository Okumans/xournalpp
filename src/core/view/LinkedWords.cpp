#include "LinkedWords.h"

#include <algorithm>  // for max, min, any_of, upper_bound
#include <cstddef>    // for size_t
#include <utility>    // for move

#include "model/Text.h"               // for Text
#include "model/TextLinkAttribute.h"  // for linkTargetOf
#include "util/Rectangle.h"           // for Rectangle

namespace xoj::view {

namespace {
struct LinkedRange {
    LinkTargetPtr target;
    guint start;  ///< in bytes
    guint end;
};

/// Sorted, without overlaps. A link over words of several styles is one range.
std::vector<LinkedRange> linkedRangesOf(PangoLayout* layout) {
    std::vector<LinkedRange> ranges;
    PangoAttrList* attributes = pango_layout_get_attributes(layout);
    if (!attributes) {
        return ranges;
    }
    GSList* list = pango_attr_list_get_attributes(attributes);
    for (GSList* item = list; item; item = item->next) {
        auto* attribute = static_cast<PangoAttribute*>(item->data);
        if (auto target = xoj::text::linkTargetOf(attribute)) {
            const guint start = std::max(attribute->start_index, ranges.empty() ? 0 : ranges.back().end);
            if (!ranges.empty() && ranges.back().end == start && sameTarget(ranges.back().target, target)) {
                ranges.back().end = std::max(start, attribute->end_index);
            } else if (start < attribute->end_index) {
                ranges.push_back({std::move(target), start, attribute->end_index});
            }
        }
        pango_attribute_destroy(attribute);
    }
    g_slist_free(list);
    return ranges;
}

/// Collects the boxes of the linked words, run by run and in one pass over the glyphs. In Pango units.
class BoxCollector {
public:
    explicit BoxCollector(const std::vector<LinkedRange>& ranges): ranges(ranges), boxes(ranges.size()) {}

    void addRun(PangoLayoutIter* iter, const char* text) {
        PangoLayoutRun* run = pango_layout_iter_get_run_readonly(iter);
        if (!run) {
            return;  // the end of a line
        }
        PangoRectangle logical;
        pango_layout_iter_get_run_extents(iter, nullptr, &logical);
        // The clusters come from left to right, whatever the direction of the text
        int x = logical.x;
        PangoGlyphItemIter cluster;
        for (gboolean more = pango_glyph_item_iter_init_start(&cluster, run, text); more;
             more = pango_glyph_item_iter_next_cluster(&cluster)) {
            const bool forward = cluster.start_glyph < cluster.end_glyph;
            const int first = forward ? cluster.start_glyph : cluster.end_glyph + 1;
            const int last = forward ? cluster.end_glyph : cluster.start_glyph + 1;
            int width = 0;
            for (int i = first; i < last; ++i) {
                width += run->glyphs->glyphs[i].geometry.width;
            }
            add(static_cast<guint>(cluster.start_index), static_cast<guint>(cluster.end_index),
                {x, logical.y, width, logical.height});
            x += width;
        }
    }
    void endLine() {
        for (const size_t i: inLine) {
            boxes[i].firstOfLine = boxes[i].boxes.size();
        }
        inLine.clear();
    }
    const std::vector<PangoRectangle>& boxesOf(size_t range) const { return boxes[range].boxes; }

private:
    void add(guint start, guint end, const PangoRectangle& box) {
        const auto after = std::upper_bound(ranges.begin(), ranges.end(), start,
                                            [](guint index, const LinkedRange& r) { return index < r.end; });
        // A ligature of linked and other letters belongs to the link
        if (after == ranges.end() || after->start >= end || box.width <= 0) {
            return;
        }
        const auto index = static_cast<size_t>(after - ranges.begin());
        auto& [found, firstOfLine] = boxes[index];
        if (found.size() == firstOfLine) {
            inLine.push_back(index);
        } else if (auto& last = found.back(); last.x + last.width == box.x) {
            const int bottom = std::max(last.y + last.height, box.y + box.height);
            last.y = std::min(last.y, box.y);
            last.height = bottom - last.y;
            last.width += box.width;
            return;
        }
        found.push_back(box);
    }

    struct Boxes {
        std::vector<PangoRectangle> boxes;
        size_t firstOfLine = 0;
    };
    const std::vector<LinkedRange>& ranges;
    std::vector<Boxes> boxes;    ///< for each range
    std::vector<size_t> inLine;  ///< the ranges that have boxes in the current line
};
}  // namespace

bool LinkedWords::contains(const xoj::util::Point<double>& p) const {
    return std::any_of(lines.begin(), lines.end(), [&](const auto& line) { return line.contains(p); });
}

namespace {
/// The lines of each range
std::vector<std::vector<UnderlineLook::Line>> linesOfRanges(const xoj::util::Matrix& matrix, PangoLayout* layout,
                                                            const std::vector<LinkedRange>& ranges) {
    BoxCollector collector(ranges);
    const char* text = pango_layout_get_text(layout);
    PangoLayoutIter* iter = pango_layout_get_iter(layout);
    const PangoLayoutLine* line = nullptr;
    do {
        if (const auto* current = pango_layout_iter_get_line_readonly(iter); current != line) {
            collector.endLine();
            line = current;
        }
        collector.addRun(iter, text);
    } while (pango_layout_iter_next_run(iter));
    pango_layout_iter_free(iter);

    std::vector<std::vector<UnderlineLook::Line>> lines(ranges.size());
    for (size_t i = 0; i < ranges.size(); ++i) {
        for (const auto& box: collector.boxesOf(i)) {
            constexpr double SCALE = PANGO_SCALE;
            lines[i].push_back(
                    UnderlineLook::line(matrix, {box.x / SCALE, box.y / SCALE, box.width / SCALE, box.height / SCALE}));
        }
    }
    return lines;
}
}  // namespace

std::vector<LinkedWords> linkedWordsOf(const xoj::util::Matrix& matrix, PangoLayout* layout) {
    std::vector<LinkedWords> words;
    const auto ranges = linkedRangesOf(layout);
    if (ranges.empty()) {
        return words;
    }
    auto lines = linesOfRanges(matrix, layout, ranges);
    words.reserve(ranges.size());
    for (size_t i = 0; i < ranges.size(); ++i) {
        if (!lines[i].empty()) {
            words.push_back({ranges[i].target, std::move(lines[i])});
        }
    }
    return words;
}

std::vector<UnderlineLook::Line> linesOfWords(const xoj::util::Matrix& matrix, PangoLayout* layout, size_t start,
                                              size_t end) {
    constexpr size_t MAX = G_MAXINT;
    const LinkedRange range{nullptr, static_cast<guint>(std::min(start, MAX)), static_cast<guint>(std::min(end, MAX))};
    return std::move(linesOfRanges(matrix, layout, {range}).front());
}

std::vector<LinkedWords> linkedWordsOf(const Text& text) {
    if (!text.hasLinkedWords() || text.isInEditing()) {
        return {};
    }
    return linkedWordsOf(text.getTransformation(), text.createFilledPangoLayout().get());
}

}  // namespace xoj::view
