/*
 * Xournal++
 *
 * A grid of page thumbnails to select pages from
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>     // for size_t
#include <functional>  // for function
#include <memory>      // for shared_ptr
#include <optional>    // for optional
#include <string>      // for string
#include <vector>      // for vector

#include <cairo.h>    // for cairo_t
#include <gtk/gtk.h>  // for GtkFlowBox, GtkWidget

#include "util/LeavableThread.h"      // for LeavableThread
#include "util/raii/CairoWrappers.h"  // for CairoSurfaceSPtr
#include "util/raii/GObjectSPtr.h"    // for GObjectSPtr, WidgetSPtr

namespace xoj::popup {

/**
 * Fills a GtkFlowBox with one card per page. The thumbnails are rendered in a worker thread, once they come into view.
 *
 * In a GtkFlowBox without a selection mode, a click toggles a page and Shift+click gives a whole range the state of the
 * page clicked before. A GtkFlowBox with one selects by itself, and the cards only show what it selected.
 */
class PageThumbnailGrid {
public:
    struct Size {
        double width;
        double height;
    };
    /// Draws a page (0-based) onto a white page, in page coordinates. What takes long, and needs nothing that goes away
    /// after stop(), is to be done without the owner
    using Renderer = std::function<void(size_t page, cairo_t* cr, xoj::util::LeavableThread::Owner& owner)>;
    /// Called once, in the worker thread, which is also where the Renderer is called and destroyed
    using RendererFactory = std::function<Renderer()>;

    /**
     * @param flowBox Usually in a GtkScrolledWindow. The grid holds it: the window may be destroyed before the grid.
     * @param pages The size of each page
     * @param maxThumbnail What the thumbnails are scaled to fit into, in pixels
     * @param selectionChanged Called whenever the user, or one of the functions below that stand for a user action,
     *                         changes the selection
     */
    PageThumbnailGrid(GtkFlowBox* flowBox, const std::vector<Size>& pages, Size maxThumbnail, RendererFactory renderer,
                      std::function<void()> selectionChanged);
    ~PageThumbnailGrid();
    PageThumbnailGrid(const PageThumbnailGrid&) = delete;
    PageThumbnailGrid& operator=(const PageThumbnailGrid&) = delete;

    const std::vector<bool>& getSelection() const;
    size_t getSelectedCount() const;
    /// Does not call selectionChanged
    void setSelection(std::vector<bool> selection);

    void toggle(size_t page, bool extendFromLast);
    void selectAll();
    void selectNone();
    void invertSelection();

    /// Scrolls to the page, once the grid has a layout
    void scrollTo(size_t page);
    /// A line below the number of the page, also read out with it
    void setNote(size_t page, const std::string& note);
    GtkWidget* getCard(size_t page) const { return cards[page].child; }
    /// To call when cards may have come into view without scrolling, as after filtering
    void refresh();
    /// Renders nothing any more. To call before what the renderer uses goes away.
    void stop();

private:
    struct Card {
        PageThumbnailGrid* grid;
        size_t page;
        int width;
        int height;
        double scale;  ///< From page coordinates to the thumbnail
        GtkWidget* child = nullptr;
        GtkWidget* box = nullptr;
        GtkWidget* thumbnail = nullptr;
        xoj::util::CairoSurfaceSPtr surface;
        bool requested = false;
    };
    struct WorkerState;

    bool flowBoxSelects() const;
    void showFlowBoxSelection();
    void createCard(Card& card, Size maxThumbnail);
    void userSelects(std::vector<bool> selection);
    bool isInView(const Card& card) const;
    void requestIfInView(Card& card);
    void startWorker();
    /// Returns false while there is no layout to scroll in
    bool tryScroll();
    void cancelScroll();
    static void draw(GtkDrawingArea* area, cairo_t* cr, int width, int height, gpointer card);

    GtkFlowBox* flowBox;
    GtkWidget* scroller;  ///< The GtkScrolledWindow around flowBox, if any
    xoj::util::WidgetSPtr flowBoxRef;
    xoj::util::GObjectSPtr<GtkAdjustment> vadjustment;  ///< That of the scroller
    gulong scrollSignal = 0;
    gulong resizeSignal = 0;
    gulong selectionSignal = 0;
    std::vector<Card> cards;  ///< Never resized: the signal handlers point into it
    std::vector<bool> selection;
    std::optional<size_t> lastToggled;
    std::optional<size_t> pendingScroll;
    guint scrollTickId = 0;
    std::function<void()> selectionChanged;

    RendererFactory rendererFactory;
    std::shared_ptr<WorkerState> state;
    xoj::util::LeavableThread worker;
};

}  // namespace xoj::popup
