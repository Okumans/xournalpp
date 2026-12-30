/*
 * Xournal++
 *
 * A rendered part of a page and the textures the canvas made of it
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <vector>   // for vector

#include <cairo.h>    // for cairo_t
#include <gdk/gdk.h>  // for GdkTexture
#include <glib.h>     // for gint64

#include "util/Range.h"             // for Range
#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr
#include "view/Mask.h"              // for Mask

struct PageViewTestPeer;

namespace xoj::gui {

/// A texture and where it is, in pixels of the layout from the upper left corner of the page
struct PageTextureTile {
    double x = 0;
    double y = 0;
    double width = 0;
    double height = 0;
    GdkTexture* texture = nullptr;
};

/**
 * Not thread-safe: its owner locks. The textures are made and released by the UI thread alone, so these functions are
 * for it only: reset(), clearTextures() and collectTiles().
 */
class RenderedPart {
public:
    bool isInitialized() const { return mask.isInitialized(); }
    /// The part of the page it shows, in page coordinates; empty if there is none
    const Range& getExtent() const { return mask.getExtent(); }
    bool isRenderedFor(double zoom, int dpiScale) const {
        return isInitialized() && mask.getZoom() == zoom && mask.getDpiScale() == static_cast<double>(dpiScale);
    }
    const xoj::view::Mask& getMask() const { return mask; }
    /// To draw on. Tell with markDirty() where it was changed
    cairo_t* getContext() { return mask.get(); }

    /**
     * Shows another render from now on.
     * @return the one before, for the caller to release it when nothing is locked
     */
    xoj::view::Mask replace(xoj::view::Mask&& render);
    void reset();

    /// This area was drawn on, in page coordinates. An invalid one stands for everything
    void markDirty(const Range& area);

    void paintTo(cairo_t* cr, cairo_filter_t filter) const { mask.paintTo(cr, filter); }
    /// For a context which may be a recording: see Mask::paintCopyTo()
    void paintCopyTo(cairo_t* cr, cairo_filter_t filter) const { mask.paintCopyTo(cr, filter); }

    struct Copied {
        size_t tiles = 0;
        gint64 pixels = 0;
    };
    /**
     * Appends the textures over `area`, in page coordinates, as they are shown at this zoom.
     * @param copyMissing false: only the textures which exist already
     * @return what had to be copied for it
     */
    Copied collectTiles(double zoom, const Range& area, bool copyMissing, std::vector<PageTextureTile>& out);
    /// They are copied again when they are needed
    void clearTextures();
    /// Whether textures were collected of the present render
    bool hasTextures() const { return !allDirty; }

    size_t getBufferBytes() const { return mask.getEstimatedMemoryBytes(); }
    size_t getTextureBytes() const;

private:
    void dropDirtyTiles();
    xoj::util::GObjectSPtr<GdkTexture> copyTile(int px, int py, int width, int height) const;

    xoj::view::Mask mask;

    /// Squares of the mask, row by row
    std::vector<xoj::util::GObjectSPtr<GdkTexture>> tiles;
    int columns = 0;
    /// What the textures do not show yet
    bool allDirty = true;
    Range dirtyArea;

    friend struct ::PageViewTestPeer;
};

}  // namespace xoj::gui
