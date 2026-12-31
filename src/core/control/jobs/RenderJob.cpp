#include "RenderJob.h"

#include <algorithm>  // for any_of, min
#include <cmath>      // for lround
#include <memory>     // for shared_ptr
#include <mutex>      // for mutex
#include <utility>    // for exchange, move
#include <vector>     // for vector

#include <cairo.h>  // for cairo_create, cairo_destroy, cairo_...
#include <glib-object.h>  // for GWeakRef
#include <gtk/gtk.h>      // for GtkWidget

#include "control/PdfPageDrawing.h"         // for drawWithPdf
#include "control/interaction/PageLinks.h"  // for linkLooksOf
#include "control/jobs/Job.h"           // for JOB_TYPE_RENDER, JobType
#include "gui/MediaAnimationController.h"
#include "gui/PageView.h"               // for XojPageView
#include "gui/XournalView.h"            // for XournalView
#include "gui/widgets/XournalWidget.h"  // for gtk_xournal_repaint
#include "model/Document.h"             // for Document
#include "model/XojPage.h"              // for Page
#include "util/Assert.h"                // for xoj_assert
#include "util/Rectangle.h"             // for Rectangle
#include "util/Util.h"                  // for execInUiThread
#include "util/raii/CairoWrappers.h"    // for CairoSurfaceSPtr, CairoSPtr
#include "util/raii/GObjectSPtr.h"      // for GObjectSPtr
#include "util/safe_casts.h"            // for strict_cast, as_signed, as_si...
#include "view/DocumentView.h"          // for DocumentView
#include "view/LinkLook.h"              // for LinkLook, LinkMarks
#include "view/Mask.h"                  // for Mask

#if defined(__has_cpp_attribute) && __has_cpp_attribute(likely)
#define XOJ_CPP20_UNLIKELY [[unlikely]]
#else
#define XOJ_CPP20_UNLIKELY
#endif

using xoj::util::Rectangle;

// Redrawing the fringe prevents artefacts when a stroke is removed, or an element whose link was marked around it.
static double renderPadding(double zoom) { return 1.0 + xoj::view::LinkLook::MAX_EXTENT_PX / zoom; }

RenderJob::RenderJob(XojPageView* view): view(view) {}

RenderJob::RenderJob(XojPageView* view, std::uint64_t preloadGeneration):
        view(view), preloadGeneration(preloadGeneration) {}

auto RenderJob::getSource() -> void* { return this->view; }

bool RenderJob::isPreload() const { return this->preloadGeneration.has_value(); }

std::optional<std::uint64_t> RenderJob::getPreloadGeneration() const { return this->preloadGeneration; }

/// Thread-safe weak reference to a widget, to be resolved in the UI thread
static auto makeWidgetRef(GtkWidget* widget) -> std::shared_ptr<GWeakRef> {
    auto* ref = new GWeakRef;
    g_weak_ref_init(ref, widget);
    return {ref, [](GWeakRef* r) {
                g_weak_ref_clear(r);
                delete r;
            }};
}

/// Calls `fun` on the UI thread, unless the page view or the canvas is gone by then
template <class Fun>
static void withPageViewInUiThread(XojPageView* pageView, GtkWidget* rawWidget, Fun fun) {
    Util::execInUiThread([pageView, w = makeWidgetRef(rawWidget), fun]() {
        if (xoj::util::GObjectSPtr<GtkWidget> widget{static_cast<GtkWidget*>(g_weak_ref_get(w.get())),
                                                     xoj::util::adopt}) {
            auto* xoj = GTK_XOURNAL(widget.get());
            if (xoj && xoj->view) {
                for (const auto& pv: xoj->view->getViewPages()) {
                    if (pv.get() == pageView) {
                        fun(*pv, widget.get());
                        break;
                    }
                }
            }
        }
    });
}

namespace {
/// Tells the tools during a render that what they draw on the present buffers would be lost with them
class ToolDrawingWatch {
public:
    ToolDrawingWatch(std::mutex& mutex, bool& rendering, std::vector<Range>& drawn):
            mutex(mutex), rendering(rendering), drawn(drawn) {
        std::lock_guard lock(mutex);
        this->rendering = true;
        this->drawn.clear();
    }
    ~ToolDrawingWatch() {
        if (this->abandoned) {
            return;
        }
        std::lock_guard lock(this->mutex);
        this->rendering = false;
        this->drawn.clear();
    }
    /// The page view is gone, and with it what this refers to
    void abandon() { this->abandoned = true; }
    ToolDrawingWatch(const ToolDrawingWatch&) = delete;
    ToolDrawingWatch& operator=(const ToolDrawingWatch&) = delete;

private:
    std::mutex& mutex;
    bool& rendering;
    std::vector<Range>& drawn;
    bool abandoned = false;
};
}  // namespace

auto RenderJob::renderArea(const Range& area, double zoom, int dpiScale, const RenderInputs& inputs)
        -> xoj::view::Mask {
    xoj::view::Mask mask(dpiScale, area, zoom, CAIRO_CONTENT_COLOR_ALPHA);
    if (!renderToBuffer(mask.get(), inputs)) {
        return {};
    }
    return mask;
}

auto RenderJob::renderAreaOf(const PartInfo& part, Range area, const RenderInputs& inputs) -> xoj::view::Mask {
    area.addPadding(renderPadding(std::min(part.zoom, inputs.linkZoom)));
    area = area.intersect(part.extent);
    if (!area.isValid() || area.getWidth() <= 0 || area.getHeight() <= 0) {
        return {};
    }
    return renderArea(area, part.zoom, part.dpiScale, inputs);
}

auto RenderJob::infoOf(const xoj::gui::RenderedPart& part) const -> std::optional<PartInfo> {
    std::lock_guard lock(this->view->drawingMutex);
    if (!part.isInitialized()) {
        return std::nullopt;
    }
    const auto& mask = part.getMask();
    return PartInfo{mask.getExtent(), mask.getZoom(), static_cast<int>(std::lround(mask.getDpiScale()))};
}

void RenderJob::renderPart(xoj::gui::RenderedPart& part, const PartInfo& wanted, bool dropOverview,
                           const RenderInputs& inputs) {
    ToolDrawingWatch watch(this->view->drawingMutex, this->view->rendering, this->view->drawnWhileRendering);
    xoj::view::Mask render = renderArea(wanted.extent, wanted.zoom, wanted.dpiScale, inputs);
    if (isSourceGone()) {
        watch.abandon();
        return;
    }
    if (!render.isInitialized()) {
        return;
    }

    // Released when nothing is locked. No other thread has a hold on them: see Mask::paintCopyTo()
    xoj::view::Mask before;
    xoj::view::Mask overviewBefore;
    for (;;) {
        std::vector<Range> drawn;
        {
            std::lock_guard lock(this->view->drawingMutex);
            drawn = std::exchange(this->view->drawnWhileRendering, {});
            if (drawn.empty()) {
                before = part.replace(std::move(render));
                if (dropOverview) {
                    overviewBefore = this->view->overview.replace({});
                }
                ++this->view->bufferGeneration;
                break;
            }
        }
        // A tool has finished an element meanwhile, which may be missing in the render
        for (const Range& area: drawn) {
            const auto patch = renderAreaOf(wanted, area, inputs);
            if (isSourceGone()) {
                watch.abandon();
                return;
            }
            if (patch.isInitialized()) {
                patch.paintTo(render.get());
            }
        }
    }
    repaintPage();
}

void RenderJob::renderTarget(const xoj::view::RenderTarget& target, bool pageChanged, const RenderInputs& inputs) {
    const PartInfo wanted{target.part, target.zoom, target.dpiScale};
    auto& buffer = this->view->buffer;
    auto& overview = this->view->overview;
    if (target.whole) {
        renderPart(buffer, wanted, true, inputs);
        return;
    }

    const PartInfo wantedOverview{target.page, xoj::view::overviewZoom(target.page), 1};
    const bool hadOverview = infoOf(overview).has_value();
    if (!hadOverview) {
        // First: it is there sooner, and must be there when the page is scrolled out of the buffer
        renderPart(overview, wantedOverview, false, inputs);
        if (isSourceGone()) {
            return;
        }
    }
    if (target.part.isValid()) {
        renderPart(buffer, wanted, false, inputs);
    } else if (pageChanged) {
        xoj::view::Mask before;
        std::lock_guard lock(this->view->drawingMutex);
        before = buffer.replace({});
        ++this->view->bufferGeneration;
    }
    if (hadOverview && pageChanged && !isSourceGone()) {
        renderPart(overview, wantedOverview, false, inputs);
    }
}

void RenderJob::rerenderRectangle(xoj::gui::RenderedPart& part, Rectangle<double> const& rect,
                                  const RenderInputs& inputs) {
    const auto info = infoOf(part);
    if (!info) {
        return;
    }
    // Nobody else replaces it, but the UI thread may delete it
    ToolDrawingWatch watch(this->view->drawingMutex, this->view->rendering, this->view->drawnWhileRendering);
    for (;;) {
        const auto render = renderAreaOf(*info, Range(rect), inputs);
        if (isSourceGone()) {
            watch.abandon();
            return;
        }
        if (!render.isInitialized()) {
            return;
        }
        std::lock_guard lock(this->view->drawingMutex);
        const auto drawn = std::exchange(this->view->drawnWhileRendering, {});
        if (std::any_of(drawn.begin(), drawn.end(),
                        [&render](const Range& r) { return r.intersect(render.getExtent()).isValid(); })) {
            continue;  // A tool has finished an element there, which may be missing in the render
        }
        if (part.isInitialized()) {
            render.paintTo(part.getContext());
            part.markDirty(render.getExtent());
            ++this->view->bufferGeneration;
        }
        return;
    }
}

void RenderJob::run() {
    if (this->preloadGeneration &&
        !this->view->getXournal()->isPreloadGenerationCurrent(*this->preloadGeneration)) {
        this->view->clearCancelledPreload(*this->preloadGeneration);
        return;
    }

    bool pageChanged = false;
    bool newTarget = false;
    bool sizeChanged = false;
    std::vector<Rectangle<double>> rerenderRects;
    xoj::view::RenderTarget target;
    RenderInputs inputs;
    {
        std::lock_guard lock(this->view->repaintRectMutex);
        pageChanged = std::exchange(this->view->rerenderComplete, false);
        newTarget = std::exchange(this->view->renderNewTarget, false) || pageChanged;
        sizeChanged = std::exchange(this->view->sizeChanged, false);
        rerenderRects = std::exchange(this->view->rerenderRects, {});
        target = this->view->requestedTarget;
        inputs.look = this->view->requestedLook;
        if (newTarget) {
            this->view->pendingPreloadGeneration.reset();
        }
    }
    auto* mc = this->view->xournal->getMediaAnimationController();
    if (mc) {
        inputs.media = mc->snapshotRenderOverridesForPage(this->view);
    }

    if (newTarget) {
        inputs.linkZoom = target.zoom;
        renderTarget(target, pageChanged, inputs);
        if (isSourceGone()) {
            return;
        }
        if (mc) {
            mc->recordPageRenderCompleted(this->view, this->view->getBufferGeneration(), /*fullPage=*/true, {},
                                          inputs.media);
        }
        {
            std::lock_guard lock(this->view->repaintRectMutex);
            if (!this->view->rerenderComplete && !this->view->renderNewTarget) {
                this->view->rerenderTargetScheduled = false;
            }
        }
        if (sizeChanged) {
            // We do not have any control on what portion of the widget needs to be redrawn. Redraw it all.
            Util::execInUiThread([w = makeWidgetRef(view->xournal->getWidget())]() {
                if (xoj::util::GObjectSPtr<GtkWidget> widget{static_cast<GtkWidget*>(g_weak_ref_get(w.get())),
                                                             xoj::util::adopt}) {
                    gtk_xournal_repaint(widget.get());
                }
            });
        }
    }

    if (pageChanged) {
        return;
    }
    // After a new target too: its overview may be older than the change
    const auto buffer = infoOf(this->view->buffer);
    inputs.linkZoom = buffer ? buffer->zoom : target.zoom;
    for (Rectangle<double> const& rect: rerenderRects) {
        rerenderRectangle(this->view->buffer, rect, inputs);
        if (!isSourceGone()) {
            rerenderRectangle(this->view->overview, rect, inputs);
        }
        if (isSourceGone()) {
            return;
        }
        if (mc) {
            mc->recordPageRenderCompleted(this->view, this->view->getBufferGeneration(), /*fullPage=*/false, {rect},
                                          inputs.media);
        }
        const double padding = renderPadding(inputs.linkZoom);
        repaintPageArea(rect.x - padding, rect.y - padding, rect.x + rect.width + padding,
                        rect.y + rect.height + padding);
    }
}

void RenderJob::repaintPage() const {
    withPageViewInUiThread(this->view, view->xournal->getWidget(),
                           [](XojPageView& pv, GtkWidget*) { pv.repaintArea(0, 0, pv.getWidth(), pv.getHeight()); });
}

void RenderJob::repaintPageArea(double x1, double y1, double x2, double y2) const {
    withPageViewInUiThread(this->view, view->xournal->getWidget(),
                           [=](XojPageView& pv, GtkWidget*) { pv.repaintArea(x1, y1, x2, y2); });
}

bool RenderJob::renderToBuffer(cairo_t* cr, const RenderInputs& inputs) {
    DocumentView localView;
    localView.setMarkAudioStroke(inputs.look.markAudioStroke);
    // Taken now and not with the job: a queued job stands for later requests too, also those for another PDF
    const std::shared_ptr<PdfCache> pdfCache = this->view->xournal->getCache();
    const xoj::view::LinkMarks linkMarks{&xoj::interaction::linkLooksOf, inputs.look.linkColor, inputs.linkZoom};
    localView.setLinkMarks(&linkMarks);
    localView.setHidden(inputs.look.hidden.get());
    localView.setMediaOverrides(inputs.media.overrides.empty() ? nullptr : &inputs.media.overrides);

    return xoj::drawWithPdf(
            *this->view->xournal->getDocument(), pdfCache, this->pdf,
            [&] { return xoj::view::PdfPartRequest::of(*this->view->page, cr); },
            [&] { localView.drawPage(this->view->page, cr, false, xoj::view::backgroundWithPdf(this->pdf)); },
            [this](const std::function<void()>& work) { return runOutsideLane(work); });
}

auto RenderJob::getType() -> JobType { return JOB_TYPE_RENDER; }
