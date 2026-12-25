/*
 * Xournal++
 *
 * A job which redraws a page or a page region
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>   // for uint64_t
#include <optional>  // for optional

#include <cairo.h>    // for cairo_surface_t
#include <gtk/gtk.h>  // for GtkWidget

#include "gui/MediaAnimationController.h"
#include "gui/PageView.h"  // for XojPageView::RenderLook

#include "Job.h"  // for Job, JobType

namespace xoj::util {
template <class T>
class Rectangle;
}  // namespace xoj::util

class RenderJob: public Job {
public:
    RenderJob(XojPageView* view);
    RenderJob(XojPageView* view, std::uint64_t preloadGeneration);

protected:
    ~RenderJob() override = default;

public:
    JobType getType() override;

    void* getSource() override;

    void run() override;

    bool isPreload() const;
    std::optional<std::uint64_t> getPreloadGeneration() const;

private:
    /// Both post the repaint to the UI thread, which knows where the page is
    void repaintPage(double jobZoom) const;

    void repaintPageArea(double x1, double y1, double x2, double y2, double jobZoom) const;

    bool rerenderRectangle(xoj::util::Rectangle<double> const& rect, double jobZoom, int jobDpiScale,
                           const XojPageView::RenderLook& look);

    void renderToBuffer(cairo_t* cr, double zoom, const XojPageView::RenderLook& look,
                        xoj::gui::MediaAnimationController::RenderOverrideSnapshot* outSnapshot = nullptr) const;

private:
    XojPageView* view;
    std::optional<std::uint64_t> preloadGeneration;
};
