#include "FlowLayout.h"

#include <algorithm>  // for max, min, clamp, partition_point
#include <numeric>    // for accumulate

namespace xoj::widgets {

namespace {
std::vector<int> columnWidths(const std::vector<FlowLayout::Size>& items, size_t columns) {
    std::vector<int> widths(columns, 0);
    size_t column = 0;
    for (const auto& item: items) {
        widths[column] = std::max(widths[column], item.width);
        column = column + 1 == columns ? 0 : column + 1;
    }
    return widths;
}

int totalWidth(const std::vector<int>& widths, int spacing) {
    return std::accumulate(widths.begin(), widths.end(), 0) + (static_cast<int>(widths.size()) - 1) * spacing;
}

size_t mostColumns(const std::vector<FlowLayout::Size>& items, const FlowLayout::Spec& spec) {
    return std::clamp<size_t>(items.size(), 1, spec.maxColumns);
}
}  // namespace

int FlowLayout::minimumWidth(const std::vector<Size>& items) { return columnWidths(items, 1).front(); }

int FlowLayout::naturalWidth(const std::vector<Size>& items, const Spec& spec) {
    return totalWidth(columnWidths(items, mostColumns(items, spec)), spec.columnSpacing);
}

FlowLayout::FlowLayout(const std::vector<Size>& items, const Spec& spec, int width): count(items.size()) {
    if (items.empty()) {
        return;
    }
    // As many as fit if all were as wide as the widest one; from there one more as long as they fit
    const int widest = std::max(1, minimumWidth(items));
    const size_t most = mostColumns(items, spec);
    const auto safe = static_cast<size_t>(std::max(0, (width + spec.columnSpacing) / (widest + spec.columnSpacing)));
    auto widths = columnWidths(items, std::clamp<size_t>(safe, 1, most));
    while (widths.size() < most) {
        auto more = columnWidths(items, widths.size() + 1);
        if (totalWidth(more, spec.columnSpacing) > width) {
            break;
        }
        widths = std::move(more);
    }

    int x = std::max(0, width - totalWidth(widths, spec.columnSpacing)) / 2;
    for (const int w: widths) {
        this->columns.push_back({x, w});
        x += w + spec.columnSpacing;
    }

    int y = 0;
    for (size_t first = 0; first < items.size(); first += widths.size()) {
        int height = 0;
        for (size_t i = first; i < std::min(first + widths.size(), items.size()); ++i) {
            height = std::max(height, items[i].height);
        }
        this->rows.push_back({y, height});
        y += height + spec.rowSpacing;
    }
}

GdkRectangle FlowLayout::getPlace(size_t item) const {
    const Track& column = this->columns[item % this->columns.size()];
    const Track& row = this->rows[item / this->columns.size()];
    return {column.start, row.start, column.size, row.size};
}

std::pair<size_t, size_t> FlowLayout::getItemsBetween(double top, double bottom) const {
    const auto first = std::partition_point(this->rows.begin(), this->rows.end(),
                                            [&](const Track& row) { return row.start + row.size <= top; });
    const auto last =
            std::partition_point(first, this->rows.end(), [&](const Track& row) { return row.start < bottom; });
    const size_t perRow = this->columns.size();
    return {std::min(this->count, static_cast<size_t>(first - this->rows.begin()) * perRow),
            std::min(this->count, static_cast<size_t>(last - this->rows.begin()) * perRow)};
}

}  // namespace xoj::widgets
