/*
 * Xournal++
 *
 * A preview entry in a sidebar
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <mutex>     // for mutex
#include <optional>  // for optional

#include <cairo.h>    // for cairo_t, cairo_surface_t
#include <glib.h>     // for gboolean
#include <gtk/gtk.h>  // for GtkWidget

#include "model/Layer.h"    // for Layer
#include "model/PageRef.h"  // for PageRef
#include "util/Recolor.h"
#include "util/raii/CairoWrappers.h"
#include "util/raii/GObjectSPtr.h"

class SidebarPreviewBase;

typedef enum {
    /**
     * Render the whole page
     */
    RENDER_TYPE_PAGE_PREVIEW = 1,

    /**
     * Render only a layer
     */
    RENDER_TYPE_PAGE_LAYER,

    /**
     * Render the stack up to a layer
     */
    RENDER_TYPE_PAGE_LAYERSTACK
} PreviewRenderType;


class SidebarPreviewBaseEntry {
public:
    /// The picture of a miniature, independent of the entry that shows it
    struct Miniature {
        xoj::util::CairoSurfaceSPtr surface;
        std::optional<Recolor> recolor;  ///< What the surface has been recoloured with
        int dpiScale = 1;
    };

    SidebarPreviewBaseEntry(SidebarPreviewBase* sidebar, const PageRef& page);
    virtual ~SidebarPreviewBaseEntry();

public:
    virtual GtkWidget* getWidget() const;
    virtual int getWidth() const;
    virtual int getHeight() const;
    virtual double getPreviewZoom() const;

    virtual void setSelected(bool selected);

    virtual void repaint();
    void repaintIfDirty();
    bool isDirty() const { return this->needsRepaint; }
    virtual void updateSize();
    GtkDrawingArea* getDrawingArea() const { return GTK_DRAWING_AREA(this->button.get()); }
    PageRef getPage() const { return this->page; }
    Miniature getMiniature();
    /// Shows a picture of the same content until the own one is rendered. Ignored if it does not fit this entry.
    void restoreMiniature(Miniature previous);
    /// A widget that shows the miniature as it is now. It outlives this entry.
    GtkWidget* createThumbnailCopy(double scale);

    /**
     * @return What should be rendered
     */
    virtual PreviewRenderType getRenderType() const = 0;
    /// The layer to be rendered, for the render types that have one
    virtual Layer::Index getLayer() const { return 0; }

private:
    static void drawCallback(GtkDrawingArea* area, cairo_t* cr, int width, int height, gpointer userData);

    /// What miniatures are to be recoloured with, if at all
    std::optional<Recolor> targetRecolor() const;
    /// Paints a miniature of this logical size, recolouring it if the surface is not recoloured yet
    static void paintMiniature(cairo_t* cr, const Miniature& miniature, const std::optional<Recolor>& recolor,
                               int width, int height);

protected:
    /// Fills the miniature with the empty page, to be shown until it is rendered
    virtual void drawLoadingPage();
    virtual void paint(cairo_t* cr);

protected:
    /**
     * If this page is currently selected
     */
    bool selected = false;

    int imageWidth;
    int imageHeight;
    int DPIscaling;  ///< 1, maybe 2 in HiDPI setups

    /**
     * The sidebar which displays the previews
     */
    SidebarPreviewBase* sidebar;

    /**
     * The page which is representated
     */
    PageRef page;

    /// Mutex protecting the miniature
    std::mutex drawingMutex{};

    /// Buffer because of performance reasons
    Miniature miniature;
    bool needsRepaint = false;
    gulong scaleNotifyId = 0;

    /// The main widget, containing the miniature
    xoj::util::WidgetSPtr button;

    friend class PreviewJob;
};
