/*
 * Xournal++
 *
 * Shows a page as it will be once it is resized or rotated
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>   // for size_t
#include <memory>    // for shared_ptr
#include <optional>  // for optional

#include <gtk/gtk.h>  // for GtkDrawingArea

#include "model/PageRef.h"            // for PageRef
#include "model/PageTransform.h"      // for PageChange
#include "util/LeavableThread.h"      // for LeavableThread
#include "util/Rectangle.h"           // for Rectangle
#include "util/raii/CairoWrappers.h"  // for CairoSurfaceSPtr

class Document;
class Settings;

namespace xoj::view {
class PdfPart;
}

namespace xoj::popup {

/**
 * The background and the annotations are rendered once per page, in another thread, and then placed separately. What
 * the page cuts off is drawn faintly beside it, and so is the outline of the page as it is now.
 */
class PageTransformPreview {
public:
    PageTransformPreview(GtkDrawingArea* area, Document* doc, Settings* settings);
    ~PageTransformPreview();
    PageTransformPreview(const PageTransformPreview&) = delete;
    PageTransformPreview& operator=(const PageTransformPreview&) = delete;

    /// @param page 0-based
    void show(size_t page, const xoj::PageChange& change);
    /// Renders nothing any more. To call before the document goes away.
    void stop();
    /// Whether the page is not there yet
    bool isRendering() const { return page && !picture; }

private:
    /// What is on a page, in page coordinates
    struct Picture {
        xoj::util::CairoSurfaceSPtr background;   ///< Covers the page. None if it only has a pattern.
        xoj::util::CairoSurfaceSPtr annotations;  ///< Also covers what is a bit outside of the page
        xoj::util::Rectangle<double> annotationsArea;
        double pixelsPerPoint = 1.0;  ///< Of both surfaces
    };
    struct WorkerState;

    void startWorker();
    static Picture render(const ConstPageRef& page, const xoj::view::PdfPart& pdf);
    void draw(cairo_t* cr, int width, int height);

    GtkDrawingArea* area;
    Document* doc;
    Settings* settings;
    std::optional<size_t> page;
    PageRef pageRef;
    xoj::PageChange change;
    std::optional<Picture> picture;

    std::shared_ptr<WorkerState> state;
    xoj::util::LeavableThread worker;
};

}  // namespace xoj::popup
