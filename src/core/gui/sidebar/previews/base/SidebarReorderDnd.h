/*
 * Xournal++
 *
 * Drag-to-reorder of the items of a sidebar list
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>   // for size_t
#include <optional>  // for optional
#include <utility>   // for pair
#include <vector>    // for vector

#include <gtk/gtk.h>

/**
 * Puts a list widget (GtkFlowBox, GtkListBox) into a scrolled window and lets its items be dragged to another place:
 * drop line, auto-scroll, and drops anywhere in the viewport, also below the last item.
 *
 * The signal handlers never refer to an item: GTK keeps the drag source of a drag alive while the items are rebuilt.
 */
class SidebarReorderDnd {
public:
    struct Line {
        double x1, y1, x2, y2;
    };

    /// What the sidebar knows about its items. All points are in drop coordinates, see getBounds().
    class Client {
    public:
        /// Returns what is dragged, or nullptr if the item cannot be dragged
        virtual GdkContentProvider* prepareDrag(GtkWidget* item) = 0;
        virtual void dragStarted(GtkWidget* item) = 0;
        /// The widget that follows the pointer. Must not refer to the item: that one may go away during the drag.
        virtual GtkWidget* createDragIcon(GtkWidget* item) const = 0;
        virtual void dragEnded() = 0;
        /**
         * The line to draw where a drop at (x, y) would go, nullopt if it would change nothing
         * @param payload nullptr as long as GTK has not read it
         */
        virtual std::optional<Line> getDropLine(const GValue* payload, double x, double y) const = 0;
        /// Returns false if nothing was done
        virtual bool drop(const GValue* payload, double x, double y) = 0;

    protected:
        ~Client() = default;
    };

    /// @param list Becomes the content of the scroller. Its direct children are the items.
    SidebarReorderDnd(GtkScrolledWindow* scroller, GtkWidget* list, GType payloadType, Client& client);
    ~SidebarReorderDnd();
    SidebarReorderDnd(const SidebarReorderDnd&) = delete;
    SidebarReorderDnd& operator=(const SidebarReorderDnd&) = delete;

    /// To be called when the items are rebuilt or renumbered: a drag under way names them as they were, so its drop
    /// does nothing
    void cancelDrag();

    /// Bounds of an item in drop coordinates
    std::optional<graphene_rect_t> getBounds(GtkWidget* item) const;
    /// Width of the area that takes drops
    double getWidth() const;

    /**
     * For items laid out in one or more columns, in reading order: the index a drop at (x, y) inserts before, and the
     * line that shows it, next to the item the pointer is on
     */
    static std::pair<size_t, Line> findGridPosition(const std::vector<graphene_rect_t>& items, double x, double y);

private:
    GtkWidget* findItem(double x, double y) const;
    void setLine(std::optional<Line> line);
    /// What the line takes of the overlay
    GdkRectangle getLineArea() const;
    /// Asks the client for the line of a drop at (x, y) and shows it
    void updateLine(double x, double y);
    void updateAutoScroll(double x, double y);
    void stopAutoScroll();

    static void draw(GtkDrawingArea* area, cairo_t* cr, int width, int height, gpointer self);

    GtkWidget* scroller;
    GtkWidget* list;
    GtkWidget* overlay;  ///< Fills the viewport: it takes the drops
    /// The drop line, and no larger: an area as high as the list would be more than cairo can take (32767 pixels) in a
    /// long one, and with GTK 4.14 the program ends there
    GtkWidget* canvas;
    GtkDragSource* dragSource;
    GtkDropTarget* dropTarget;
    Client& client;

    GtkWidget* pressedItem = nullptr;  ///< Set from "prepare" to "drag-begin" only
    /// A drag started here and the items are still those it started with. Drags from elsewhere do not count.
    bool dragValid = false;
    std::optional<Line> line;
    guint autoScrollTickId = 0;
    double autoScrollSpeed = 0.0;
    double pointerX = 0.0;  ///< Last drop position: auto-scroll moves the items under a pointer that stays
    double pointerY = 0.0;
};
