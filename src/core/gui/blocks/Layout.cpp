/*
 * Xournal++
 *
 * The layout of blocks in a column and in a row
 *
 * @license GNU GPLv2 or later
 */

#include "Layout.h"

#include <algorithm>  // for clamp, max, min
#include <numeric>    // for accumulate
#include <utility>    // for move

namespace xoj::blocks {
namespace {

constexpr const char* LAYOUT = "xoj-layout";
constexpr const char* END_ROOM = "xoj-end-room";
/// Of the padding of the panel. At the end lie the handle and a scrollbar, so that there is at least this much
constexpr int EDGE_NARROW = 10, EDGE = 12, EDGE_WIDE = 16;
constexpr int END_NARROW = 13, END = 14;
/// In a row, a block which takes what is left wants at least this much, so that it is not squeezed beside a button
constexpr int LEAST_WANTED = 100;

struct Size {
    int least;
    int natural;
};
Size measured(GtkWidget* widget, GtkOrientation orientation, int forSize) {
    Size size{0, 0};
    gtk_widget_measure(widget, orientation, forSize, &size.least, &size.natural, nullptr, nullptr);
    return size;
}

void place(GtkWidget* box, GtkWidget* child, int x, int y, int width, int height, int boxWidth) {
    // Start and end turn with the reading direction
    if (gtk_widget_get_direction(box) == GTK_TEXT_DIR_RTL) {
        x = boxWidth - x - width;
    }
    const GtkAllocation at{x, y, width, height};
    gtk_widget_size_allocate(child, &at, -1);
}

}  // namespace

int endRoomOf(GtkWidget* widget) { return GPOINTER_TO_INT(g_object_get_data(G_OBJECT(widget), END_ROOM)); }

void BoxLayout::attach(GtkWidget* box, BoxLayout* layout) {
    g_object_set_data_full(G_OBJECT(box), LAYOUT, layout, +[](gpointer d) { delete static_cast<BoxLayout*>(d); });
    gtk_widget_set_layout_manager(
            box,
            gtk_custom_layout_new(
                    +[](GtkWidget*) { return GTK_SIZE_REQUEST_HEIGHT_FOR_WIDTH; },
                    +[](GtkWidget* w, GtkOrientation orientation, int forSize, int* least, int* natural,
                        int* leastBaseline, int* naturalBaseline) {
                        static_cast<BoxLayout*>(g_object_get_data(G_OBJECT(w), LAYOUT))
                                ->measure(w, orientation, forSize, least, natural);
                        *leastBaseline = *naturalBaseline = -1;
                    },
                    +[](GtkWidget* w, int width, int height, int) {
                        static_cast<BoxLayout*>(g_object_get_data(G_OBJECT(w), LAYOUT))->allocate(w, width, height);
                    }));
}

void BoxLayout::set(BoxLook newLook, std::vector<Traits> newChildren) {
    look = newLook;
    traits = std::move(newChildren);
}

std::vector<BoxLayout::Child> BoxLayout::childrenOf(GtkWidget* box) const {
    std::vector<Child> children;
    size_t at = 0;
    for (GtkWidget* c = gtk_widget_get_first_child(box); c; c = gtk_widget_get_next_sibling(c), ++at) {
        if (gtk_widget_should_layout(c)) {
            children.push_back({c, at < traits.size() ? traits[at] : Traits{}});
        }
    }
    return children;
}

BoxLayout::Padding BoxLayout::paddingOf(int panelWidth) const {
    const bool narrow = panelWidth < NARROW;
    int pixels = STEPS[look.padding].pixels;
    if (!look.isContent) {
        pixels = narrow ? std::min(pixels, MOST_PADDING_NARROW) : pixels;
        return {pixels, pixels, pixels, pixels};
    }
    if (look.padding == NONE_STEP) {
        return {0, 0, 0, 0};
    }
    if (look.padding == MD) {
        pixels = narrow ? EDGE_NARROW : panelWidth < WIDE ? EDGE : EDGE_WIDE;
    } else if (narrow) {
        pixels = std::min(pixels, MOST_PADDING_NARROW);
    }
    // The view keeps the handle free already
    const int end = std::max(pixels, narrow ? END_NARROW : END) - PANEL_HANDLE;
    return {pixels, end, pixels, pixels};
}

// ------------------------------------------------------------------------------------------------- column

namespace {
/// The room between two blocks of a column
int spaceBetween(int gap, const Traits& above, const Traits& below) {
    const int usual = STEPS[gap].pixels;
    if (gap == NONE_STEP || above.holdsNext) {
        return usual;
    }
    // Buttons after buttons start nothing new
    const int more = std::max(below.isAction && above.isAction ? 0 : below.stepsAbove, above.stepsAfter);
    return more ? STEPS[std::min(gap + more, static_cast<int>(XXL))].pixels : usual;
}

int widthInColumn(GtkWidget* child, const Traits& traits, Align align, int inner) {
    if (align == Align::FILL || traits.fillsWidth) {
        return inner;
    }
    const Size width = measured(child, GTK_ORIENTATION_HORIZONTAL, -1);
    return std::clamp(width.natural, std::min(width.least, inner), inner);
}
}  // namespace

void ColumnLayout::measure(GtkWidget* box, GtkOrientation orientation, int forSize, int* least, int* natural) {
    const auto children = childrenOf(box);
    const bool across = orientation == GTK_ORIENTATION_HORIZONTAL;
    const int panel = look.isContent && !across && forSize >= 0 ?
                              forSize + (look.padding == NONE_STEP ? 0 : PANEL_HANDLE) :
                              host->getPanelWidth();
    if (look.isContent && !across && forSize >= 0) {
        host->notePanelWidth(panel);
    }
    const Padding pad = paddingOf(panel);
    *least = *natural = 0;
    if (across) {
        for (const auto& [child, traits]: children) {
            const Size size = measured(child, orientation, -1);
            *least = std::max(*least, size.least);
            *natural = std::max(*natural, size.natural);
        }
        *least += pad.start + pad.end;
        *natural += pad.start + pad.end;
        return;
    }
    const int inner = forSize < 0 ? -1 : std::max(0, forSize - pad.start - pad.end);
    for (size_t i = 0; i < children.size(); ++i) {
        const auto& [child, traits] = children[i];
        const int width = inner < 0 ? -1 :
                                      std::max(measured(child, GTK_ORIENTATION_HORIZONTAL, -1).least,
                                               widthInColumn(child, traits, look.align, inner));
        const Size size = measured(child, orientation, width);
        const int space = i == 0 ? 0 : spaceBetween(look.gap, children[i - 1].traits, traits);
        *least += space +
                  (traits.shrinks ? std::max(size.least, std::min(size.natural, MIN_SCROLLING_HEIGHT)) : size.natural);
        *natural += space + size.natural;
    }
    *least += pad.top + pad.bottom;
    *natural = std::max(*natural + pad.top + pad.bottom, *least);
}

void ColumnLayout::allocate(GtkWidget* box, int width, int height) {
    const auto children = childrenOf(box);
    if (look.isContent) {
        host->notePanelWidth(width + (look.padding == NONE_STEP ? 0 : PANEL_HANDLE));
    }
    const Padding pad = paddingOf(host->getPanelWidth());
    const int inner = std::max(0, width - pad.start - pad.end);

    struct Item {
        int width, height, least, space;
    };
    std::vector<Item> items;
    items.reserve(children.size());
    int room = height - pad.top - pad.bottom;
    for (size_t i = 0; i < children.size(); ++i) {
        const auto& [child, traits] = children[i];
        const int w = std::max(measured(child, GTK_ORIENTATION_HORIZONTAL, -1).least,
                               widthInColumn(child, traits, look.align, inner));
        const Size size = measured(child, GTK_ORIENTATION_VERTICAL, w);
        const int space = i == 0 ? 0 : spaceBetween(look.gap, children[i - 1].traits, traits);
        items.push_back({w, size.natural, std::max(size.least, std::min(size.natural, MIN_SCROLLING_HEIGHT)), space});
        room -= space + (traits.shrinks ? 0 : size.natural);
    }
    // Those which shrink share what is there: none gets more than it needs, and none less than its least
    std::vector<size_t> open;
    for (size_t i = 0; i < children.size(); ++i) {
        if (children[i].traits.shrinks) {
            open.push_back(i);
        }
    }
    std::sort(open.begin(), open.end(), [&](size_t a, size_t b) { return items[a].height < items[b].height; });
    int left = std::max(0, room);
    for (size_t n = 0; n < open.size(); ++n) {
        Item& item = items[open[n]];
        const int share = left / static_cast<int>(open.size() - n);
        item.height = std::max(item.least, std::min(item.height, share));
        left -= item.height;
    }
    // What is still left goes to those which grow
    int used = pad.top + pad.bottom;
    int growing = 0;
    for (size_t i = 0; i < children.size(); ++i) {
        used += items[i].space + items[i].height;
        growing += children[i].traits.growsDown ? 1 : 0;
    }
    int rest = std::max(0, height - used);
    for (size_t i = 0; i < children.size() && growing > 0; ++i) {
        if (children[i].traits.growsDown) {
            const int share = rest / growing--;
            items[i].height += share;
            rest -= share;
        }
    }

    int y = pad.top;
    for (size_t i = 0; i < children.size(); ++i) {
        const Item& item = items[i];
        const int free = inner - item.width;
        const int x = pad.start + (look.align == Align::CENTER ? free / 2 : look.align == Align::END ? free : 0);
        y += item.space;
        int reaches = 0;
        if (look.isContent && children[i].traits.takesEnd) {
            reaches = pad.end;
            g_object_set_data(G_OBJECT(children[i].widget), END_ROOM, GINT_TO_POINTER(reaches));
        }
        place(box, children[i].widget, x, y, item.width + reaches, item.height, width);
        y += item.height;
    }
}

// ------------------------------------------------------------------------------------------------- row

int evenColumns(int count, int widest, int gap, int width) {
    for (int columns = count; columns > 1; --columns) {
        if (count % columns == 0 && columns * (widest + gap) - gap <= width) {
            return columns;
        }
    }
    return 1;
}

namespace {
struct Line {
    std::vector<size_t> children;
    std::vector<int> widths;
    int height = 0;
};

/// Which children stand in which line, and how wide each is
template <class Child>
std::vector<Line> linesOf(const std::vector<Child>& children, int width, int gap, Align align) {
    std::vector<Line> lines;
    const auto naturalOf = [&](size_t i) { return measured(children[i].widget, GTK_ORIENTATION_HORIZONTAL, -1); };
    if (!children.empty() &&
        std::all_of(children.begin(), children.end(), [](const Child& c) { return c.traits.isAction; })) {
        int widest = 0;
        for (size_t i = 0; i < children.size(); ++i) {
            widest = std::max(widest, naturalOf(i).natural);
        }
        const int columns = evenColumns(static_cast<int>(children.size()), widest, gap, width);
        const int each = align == Align::FILL ? (width - (columns - 1) * gap) / columns : std::min(widest, width);
        for (size_t i = 0; i < children.size(); ++i) {
            if (i % static_cast<size_t>(columns) == 0) {
                lines.emplace_back();
            }
            lines.back().children.push_back(i);
            lines.back().widths.push_back(each);
        }
    } else {
        int used = 0;
        for (size_t i = 0; i < children.size(); ++i) {
            const Size size = naturalOf(i);
            const Traits& traits = children[i].traits;
            const int wanted =
                    traits.wantsWidth ? std::min(size.natural, std::max(size.least, LEAST_WANTED)) : size.natural;
            const int wish = std::min(wanted, width);
            if (lines.empty() || used + gap + wish > width) {
                lines.emplace_back();
                used = -gap;
            }
            used += gap + wish;
            lines.back().children.push_back(i);
            lines.back().widths.push_back(wish);
        }
        for (Line& line: lines) {
            const int sum = std::accumulate(line.widths.begin(), line.widths.end(), 0);
            int rest = std::max(0, width - sum - gap * static_cast<int>(line.widths.size() - 1));
            const auto takes = [&](size_t n) {
                const Traits& traits = children[line.children[n]].traits;
                return traits.stretches || traits.wantsWidth;
            };
            int sharing = 0;
            for (size_t n = 0; n < line.children.size(); ++n) {
                sharing += takes(n) ? 1 : 0;
            }
            const bool all = sharing == 0 && align == Align::FILL;
            sharing = all ? static_cast<int>(line.children.size()) : sharing;
            for (size_t n = 0; n < line.children.size() && sharing > 0; ++n) {
                if (!all && !takes(n)) {
                    continue;
                }
                int more = rest / sharing--;
                // Where the row is not filled, a text gets no wider than it is
                const Traits& traits = children[line.children[n]].traits;
                if (align != Align::FILL && !traits.stretches) {
                    more = std::min(more, std::max(0, naturalOf(line.children[n]).natural - line.widths[n]));
                }
                line.widths[n] += more;
                rest -= more;
            }
        }
    }
    for (Line& line: lines) {
        for (size_t n = 0; n < line.children.size(); ++n) {
            GtkWidget* child = children[line.children[n]].widget;
            const int least = measured(child, GTK_ORIENTATION_HORIZONTAL, -1).least;
            line.widths[n] = std::max(line.widths[n], least);
            line.height = std::max(line.height, measured(child, GTK_ORIENTATION_VERTICAL, line.widths[n]).natural);
        }
    }
    return lines;
}
}  // namespace

void RowLayout::measure(GtkWidget* box, GtkOrientation orientation, int forSize, int* least, int* natural) {
    const auto children = childrenOf(box);
    const Padding pad = paddingOf(host->getPanelWidth());
    const int gap = STEPS[look.gap].pixels;
    *least = *natural = 0;
    if (orientation == GTK_ORIENTATION_HORIZONTAL) {
        for (const auto& [child, traits]: children) {
            const Size size = measured(child, orientation, -1);
            *least = std::max(*least, size.least);
            *natural += size.natural + (*natural ? gap : 0);
        }
        *least += pad.start + pad.end;
        *natural = std::max(*natural + pad.start + pad.end, *least);
        return;
    }
    int width = forSize - pad.start - pad.end;
    if (forSize < 0) {
        width = G_MAXINT / 2;
    }
    int height = 0;
    for (const Line& line: linesOf(children, std::max(0, width), gap, look.align)) {
        height += line.height + (height ? gap : 0);
    }
    *least = *natural = height + pad.top + pad.bottom;
}

void RowLayout::allocate(GtkWidget* box, int width, int) {
    const auto children = childrenOf(box);
    const Padding pad = paddingOf(host->getPanelWidth());
    const int gap = STEPS[look.gap].pixels;
    const int inner = std::max(0, width - pad.start - pad.end);
    const bool buttonsOnly =
            std::all_of(children.begin(), children.end(), [](const Child& c) { return c.traits.isAction; });
    int y = pad.top;
    for (const Line& line: linesOf(children, inner, gap, look.align)) {
        const int used =
                std::accumulate(line.widths.begin(), line.widths.end(), gap * static_cast<int>(line.widths.size() - 1));
        const int free = std::max(0, inner - used);
        int x = pad.start + (look.align == Align::CENTER ? free / 2 : look.align == Align::END ? free : 0);
        for (size_t n = 0; n < line.children.size(); ++n) {
            const Child& child = children[line.children[n]];
            // A button or a tag beside a long text stays one
            const int high = !buttonsOnly && child.traits.keepsHeight ?
                                     measured(child.widget, GTK_ORIENTATION_VERTICAL, line.widths[n]).natural :
                                     line.height;
            place(box, child.widget, x, y + (line.height - high) / 2, line.widths[n], high, width);
            x += line.widths[n] + gap;
        }
        y += line.height + gap;
    }
}

}  // namespace xoj::blocks
