#include "DrawingOverlayView.h"

#include <utility>

#include "model/Drawing.h"
#include "util/raii/CairoWrappers.h"
#include "view/DrawingView.h"
#include "view/Repaintable.h"
#include "view/View.h"

using namespace xoj::view;

DrawingPreview::DrawingPreview(): views(std::make_shared<xoj::util::DispatchPool<DrawingOverlayView>>()) {}

DrawingPreview::~DrawingPreview() { views->dispatchAndClear(current.get()); }

void DrawingPreview::show(std::shared_ptr<const Drawing> drawing) {
    const auto before = std::exchange(current, std::move(drawing));
    views->dispatch(before.get(), current.get());
}

auto DrawingPreview::createView(const OverlayBase& gesture, Repaintable* parent) const -> std::unique_ptr<OverlayView> {
    return std::make_unique<DrawingOverlayView>(*this, gesture, parent, views);
}

DrawingOverlayView::DrawingOverlayView(const DrawingPreview& preview, const OverlayBase& gesture, Repaintable* parent,
                                       const std::shared_ptr<xoj::util::DispatchPool<DrawingOverlayView>>& pool):
        OverlayView(parent), preview(preview), gesture(gesture) {
    registerToPool(pool);
    // The press which started the gesture may have shown something before this view was made
    on(nullptr, preview.drawing());
}

DrawingOverlayView::~DrawingOverlayView() noexcept { unregisterFromPool(); }

void DrawingOverlayView::draw(cairo_t* cr) const {
    if (const Drawing* drawing = preview.drawing()) {
        // A preview is painted anew at every motion of the pen: coarser edges and curves, which are hardly seen while
        // it moves, take a third off the time. Exports and elements keep the full quality.
        xoj::util::CairoSaveGuard guard(cr);
        cairo_set_antialias(cr, CAIRO_ANTIALIAS_FAST);
        cairo_set_tolerance(cr, 0.25);
        drawDrawing(*drawing, Context::createDefault(cr, parent->getDpiScaleFactor()));
    }
}

bool DrawingOverlayView::isViewOf(const OverlayBase* overlay) const { return overlay == &gesture; }

Range DrawingOverlayView::getOverlayBounds() const {
    const Drawing* drawing = preview.drawing();
    const Range range = drawing ? drawing->repaintBounds(parent->getZoom()) : Range();
    // An invalid range would mean "the whole page"
    return range.isValid() ? range : Range(0, 0, 0, 0);
}

void DrawingOverlayView::on(const Drawing* before, const Drawing* after) const {
    // The two places are asked for separately: they may be far apart
    for (const Drawing* drawing: {before, after}) {
        if (drawing) {
            if (const Range range = drawing->repaintBounds(parent->getZoom()); range.isValid()) {
                parent->flagDirtyRegion(range);
            }
        }
    }
}

void DrawingOverlayView::deleteOn(const Drawing* before) {
    const Range range = before ? before->repaintBounds(parent->getZoom()) : Range();
    parent->deleteOverlayView(this, range.isValid() ? range : Range(0, 0, 0, 0));
}
