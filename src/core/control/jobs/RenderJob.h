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

#include "gui/MediaAnimationController.h"
#include "gui/PageView.h"      // for XojPageView::RenderLook
#include "gui/RenderedPart.h"  // for RenderedPart
#include "util/Range.h"        // for Range
#include "view/Mask.h"         // for Mask
#include "view/PdfPart.h"      // for PdfPart
#include "view/RenderPlan.h"   // for RenderTarget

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
    /// What the page is drawn with besides the document
    struct RenderInputs {
        XojPageView::RenderLook look;
        xoj::gui::MediaAnimationController::RenderOverrideSnapshot media;
        /// The marks of links have the same size at every zoom
        double linkZoom = 1.0;
    };
    /// Which area of the page a buffer shows, and how finely
    struct PartInfo {
        Range extent;
        double zoom;
        int dpiScale;
    };

    /// Both post the repaint to the UI thread, which knows where the page is
    void repaintPage() const;
    void repaintPageArea(double x1, double y1, double x2, double y2) const;

    /// Renders the buffer, and the overview if the buffer is not the whole page
    void renderTarget(const xoj::view::RenderTarget& target, bool pageChanged, const RenderInputs& inputs);
    /// Renders one of them anew. The canvas shows the old one until the new one is complete
    void renderPart(xoj::gui::RenderedPart& part, const PartInfo& wanted, bool dropOverview,
                    const RenderInputs& inputs);
    /// Renders a changed area of one of them, as much as it shows of it
    void rerenderRectangle(xoj::gui::RenderedPart& part, xoj::util::Rectangle<double> const& rect,
                           const RenderInputs& inputs);

    /// Not initialized if nothing was drawn, see xoj::drawWithPdf(): the canvas keeps what it has.
    /// Whoever calls it, or one of the next two, has to ask isSourceGone() before using the view again
    xoj::view::Mask renderArea(const Range& area, double zoom, int dpiScale, const RenderInputs& inputs);
    /// The area with the fringe of what is drawn in it, but nothing outside of the part. Not initialized if that is all
    xoj::view::Mask renderAreaOf(const PartInfo& part, Range area, const RenderInputs& inputs);
    /// @return false if nothing was drawn
    bool renderToBuffer(cairo_t* cr, const RenderInputs& inputs);

    std::optional<PartInfo> infoOf(const xoj::gui::RenderedPart& part) const;

private:
    XojPageView* view;
    std::optional<std::uint64_t> preloadGeneration;
    /// The PDF under what was drawn last. Kept, as what a tool draws meanwhile is rendered with it once more
    xoj::view::PdfPart pdf;
};
