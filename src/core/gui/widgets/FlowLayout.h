/*
 * Xournal++
 *
 * Where a GtkFlowBox puts its children
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <utility>  // for pair
#include <vector>   // for vector

#include <gdk/gdk.h>  // for GdkRectangle

namespace xoj::widgets {

/**
 * Lays items out in rows from left to right as a GtkFlowBox does which is not homogeneous and centred: as many columns
 * as fit, each as wide as its widest item, each row as high as its highest one. It needs the sizes of the items only,
 * so it is quick for thousands of them.
 */
class FlowLayout {
public:
    struct Size {
        int width = 0;
        int height = 0;
        bool operator==(const Size&) const = default;
    };
    struct Spec {
        size_t maxColumns = 1;
        int columnSpacing = 0;
        int rowSpacing = 0;
    };

    FlowLayout() = default;
    FlowLayout(const std::vector<Size>& items, const Spec& spec, int width);

    size_t getColumns() const { return this->columns.size(); }
    int getHeight() const { return this->rows.empty() ? 0 : this->rows.back().start + this->rows.back().size; }
    /// The place of an item, with the first column on the left
    GdkRectangle getPlace(size_t item) const;
    /// The first item of the rows which touch the heights from `top` to `bottom`, and the one behind the last of them
    std::pair<size_t, size_t> getItemsBetween(double top, double bottom) const;

    static int minimumWidth(const std::vector<Size>& items);
    /// The width for as many columns as allowed
    static int naturalWidth(const std::vector<Size>& items, const Spec& spec);

private:
    struct Track {
        int start = 0;
        int size = 0;
    };
    std::vector<Track> columns;
    std::vector<Track> rows;
    size_t count = 0;
};

}  // namespace xoj::widgets
