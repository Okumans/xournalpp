/*
 * Xournal++
 *
 * The numbers of the look, and the layout of blocks in a column and in a row
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>   // for size_t
#include <iterator>  // for size
#include <vector>    // for vector

#include <gtk/gtk.h>  // for GtkWidget

#include "Block.h"  // for Align, Traits, BlockHost

namespace xoj::blocks {

/// One scale of distances, for the author and for the app. Pixels at a text of 100 %
struct Step {
    const char* name;
    int pixels;
};
inline constexpr Step STEPS[] = {{"none", 0}, {"xs", 4}, {"sm", 6}, {"md", 12}, {"lg", 18}, {"xl", 24}, {"2xl", 32}};
enum StepPlace { NONE_STEP, XS, SM, MD, LG, XL, XXL };
static_assert(std::size(STEPS) == XXL + 1);

/// A panel which is narrower has less room at the edges, and no padding over MOST_PADDING_NARROW
inline constexpr int NARROW = 220;
inline constexpr int MOST_PADDING_NARROW = 16;
/// From this width of the panel on there is more room at the edges
inline constexpr int WIDE = 280;
/// Widths of the panel with the same number have the same distances
constexpr int widthClass(int panelWidth) { return panelWidth < NARROW ? 0 : panelWidth < WIDE ? 1 : 2; }
/// The sidebar has a handle for its width which lies over the end of the panel
inline constexpr int PANEL_HANDLE = 8;
/// A list and a growing column are never lower than this
inline constexpr int MIN_SCROLLING_HEIGHT = 120;

/// What a column or a row says about its look
struct BoxLook {
    int gap = MD;                      ///< A place in STEPS
    int padding = NONE_STEP;           ///< The same
    Align align = Align::FILL;         ///< Where the blocks stand
    const char* background = nullptr;  ///< The name of a hue, see Colors.h
    bool isContent = false;            ///< The column which holds all of a panel
};

/// Lays a GtkBox out which has the blocks as children. The box owns it
class BoxLayout {
public:
    virtual ~BoxLayout() = default;
    /// Takes the box over: from now on this layout places its children
    static void attach(GtkWidget* box, BoxLayout* layout);

    /// What the children are like, in their order
    void set(BoxLook newLook, std::vector<Traits> newChildren);
    void setHost(BlockHost* newHost) { host = newHost; }

    virtual void measure(GtkWidget* box, GtkOrientation orientation, int forSize, int* least, int* natural) = 0;
    virtual void allocate(GtkWidget* box, int width, int height) = 0;

protected:
    struct Child {
        GtkWidget* widget;
        Traits traits;
    };
    /// The visible ones
    std::vector<Child> childrenOf(GtkWidget* box) const;
    /// The distance on each side of the box, for this width of the panel
    struct Padding {
        int start, end, top, bottom;
    };
    Padding paddingOf(int panelWidth) const;

    BoxLook look;
    BlockHost* host = nullptr;

private:
    std::vector<Traits> traits;
};

class ColumnLayout final: public BoxLayout {
public:
    void measure(GtkWidget* box, GtkOrientation orientation, int forSize, int* least, int* natural) override;
    void allocate(GtkWidget* box, int width, int height) override;
};

class RowLayout final: public BoxLayout {
public:
    void measure(GtkWidget* box, GtkOrientation orientation, int forSize, int* least, int* natural) override;
    void allocate(GtkWidget* box, int width, int height) override;
};

/// The room at the end of the panel into which this widget reaches, see Traits::takesEnd
int endRoomOf(GtkWidget* widget);

/// How many buttons stand in each line, if there are `count` of them, all of them `widest` wide: all lines alike, so
/// that none is left alone
int evenColumns(int count, int widest, int gap, int width);

}  // namespace xoj::blocks
