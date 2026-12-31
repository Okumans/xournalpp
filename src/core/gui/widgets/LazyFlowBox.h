/*
 * Xournal++
 *
 * A flow box which has widgets only for the items in sight
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>   // for size_t
#include <optional>  // for optional
#include <vector>    // for vector

#include <gtk/gtk.h>

#include "util/raii/GObjectSPtr.h"  // for WidgetSPtr

#include "FlowLayout.h"  // for FlowLayout

namespace xoj::widgets {

/**
 * Looks and behaves like a GtkFlowBox without a selection, in a GtkScrolledWindow. Its owner knows how large each item
 * will be. So the place of each item is known, and only those in and near the visible part need a widget. The item
 * with the keyboard focus keeps its widget wherever it is.
 *
 * GtkGridView would do without the sizes, but guesses the height of rows it has not shown: the place to scroll to, the
 * scrollbar and the place of a drop would be guesses too. It also stretches its columns over the whole width.
 */
class LazyFlowBox {
public:
    class Client {
    public:
        /**
         * Measures what the size of an item depends on besides the item itself, such as the style.
         * Returns whether that has changed since the last call.
         */
        virtual bool measureItemFrame() = 0;
        /// The size of the item's widget
        virtual FlowLayout::Size getItemSize(size_t index) const = 0;
        /// Makes the widget, see newItem()
        virtual GtkWidget* makeItem(size_t index) = 0;
        /// The widget of the item has been taken out of the list
        virtual void dropItem(size_t index) = 0;
        /// The list has been laid out after a change of its items or its width, or after it was hidden: the places hold
        /// from now on
        virtual void listLaidOut() = 0;
        /// Which item the keyboard comes to from outside of the list. Nothing for the one at that end of it
        virtual std::optional<size_t> getItemToEnter() const = 0;

    protected:
        ~Client() = default;
    };

    LazyFlowBox(Client& client, const FlowLayout::Spec& spec);
    ~LazyFlowBox();
    LazyFlowBox(const LazyFlowBox&) = delete;
    LazyFlowBox& operator=(const LazyFlowBox&) = delete;

    GtkWidget* getWidget() const { return this->widget.get(); }
    /// To be called once, when the list is in the scrolled window, directly or in something as large as it
    void followScroller(GtkScrolledWindow* scroller);

    /// An empty widget for an item. It is styled and read out as a GtkFlowBoxChild.
    static GtkWidget* newItem(GtkWidget* content);
    /// Adds a widget which is never seen, to be measured with the style of the items
    void addProbe(GtkWidget* probe);

    /// Drops all widgets
    void reset(size_t count);
    void insert(size_t index);
    void remove(size_t index);
    void move(size_t from, size_t to);
    /// The size of an item has changed
    void resize();

    /// The item of a widget
    std::optional<size_t> indexOf(GtkWidget* item) const;
    /**
     * The place of an item in the list, also if it has no widget. It takes in changes which GTK has not laid out yet,
     * and the scrollbar then already reaches there, but only for the width the list has: it can get another one with
     * its items. See isLaidOut(). Nothing if the list never was on screen.
     */
    std::optional<GdkRectangle> getPlace(size_t index);
    /// Those of all items, empty if the list never was on screen
    std::vector<GdkRectangle> getPlaces();
    /// False from a change, or from when the list is shown, until the call of listLaidOut()
    bool isLaidOut() const { return this->laidOut; }

    struct Class;  ///< The functions which GTK calls

private:
    void updateSizes();
    /// Brings the layout on screen up to date, for this width
    void updateLayout(int width);
    /// What GTK asks for: it leaves the layout on screen alone
    int heightForWidth(int width);
    /// In the layout on screen
    GdkRectangle placeOf(size_t index) const;
    void allocate(int width);
    GtkWidget* ensureItem(size_t index);
    void allocateItem(size_t index);
    void drop(size_t index);
    void announcePositions();
    /// The visible part of the list, with this much of its height added above and below
    std::pair<double, double> getSight(double margin) const;
    bool isInSight() const;
    std::optional<size_t> getFocusedItem() const;

    bool focus(GtkDirectionType direction);
    bool moveFocus(GtkMovementStep step, int count);
    bool focusItem(size_t index, GtkDirectionType direction);

    Client& client;
    FlowLayout::Spec spec;
    xoj::util::WidgetSPtr widget;
    xoj::util::GObjectSPtr<GtkAdjustment> vadjustment;
    GtkWidget* scrolled = nullptr;  ///< What moves in the scrolled window: the list or its ancestor

    std::vector<GtkWidget*> items;  ///< nullptr for an item without a widget
    std::vector<GtkWidget*> probes;
    std::vector<FlowLayout::Size> sizes;
    FlowLayout layout;
    std::optional<int> layoutWidth;  ///< The width the layout is for, none if it is out of date
    int width = 0;                   ///< The last width given by GTK
    bool laidOut = false;
    std::optional<int> measuredWidth;  ///< The width of the last answer to GTK, none if it is out of date
    int measuredHeight = 0;
};

}  // namespace xoj::widgets
