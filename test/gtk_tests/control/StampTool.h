/*
 * Xournal++
 *
 * A tool which only the tests know: a red box from the press to the pointer, and a stroke when released
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>
#include <string>
#include <vector>

#include "control/ToolHandler.h"
#include "control/canvastool/CanvasTool.h"
#include "control/canvastool/CanvasToolRegistry.h"
#include "control/tools/InputHandler.h"
#include "control/toolstyle/ToolController.h"  // for ToolController
#include "gui/inputdevices/InputContext.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/inputdevices/PositionInputData.h"
#include "gui/widgets/XournalWidget.h"
#include "model/Drawing.h"
#include "model/PageRef.h"
#include "model/Point.h"
#include "undo/ElementSteps.h"
#include "undo/UndoRedoHandler.h"
#include "util/DispatchPool.h"
#include "util/Range.h"
#include "util/raii/CairoWrappers.h"
#include "view/Repaintable.h"
#include "view/overlays/DrawingOverlayView.h"
#include "view/overlays/OverlayView.h"

#include "DocumentEdit.h"

namespace xoj::test {

/// What the tool saw
using Log = std::vector<std::string>;

class StampHandler;

/// A red box from the press to the pointer
class StampView: public xoj::view::OverlayView, public xoj::util::Listener<StampView> {
public:
    StampView(const StampHandler& handler, xoj::view::Repaintable* parent);
    ~StampView() noexcept override { unregisterFromPool(); }
    void draw(cairo_t* cr) const override;
    bool isViewOf(const OverlayBase* overlay) const override;
    Range getOverlayBounds() const override;

    void on(const Range& damaged) { parent->flagDirtyRegion(damaged); }
    void deleteOn(const Range& damaged) { parent->deleteOverlayView(this, damaged); }  // deletes *this

private:
    const StampHandler& handler;
};

/// How the tool shows its preview: with a view of its own, or as a Drawing (as tools of plugins will)
enum class StampPreview { OWN_VIEW, DRAWING };

class StampHandler: public InputHandler {
public:
    StampHandler(Control* control, const PageRef& page, Log& log, Persistence kept = Persistence::NONE,
                 StampPreview preview = StampPreview::OWN_VIEW):
            InputHandler(control, page), log(log), kept(kept), previewKind(preview) {}

    /// Unless it is NONE, the preview stays after the release
    Persistence persistence() const override { return kept; }

    void onButtonPressEvent(const PositionInputData& pos, double zoom) override {
        log.emplace_back("press");
        start = end = Point(pos.x / zoom, pos.y / zoom);
    }
    bool onMotionNotifyEvent(const PositionInputData& pos, double zoom) override {
        log.emplace_back("move");
        end = Point(pos.x / zoom, pos.y / zoom);
        pool->dispatch(box());
        showDrawing();
        return true;
    }
    void onButtonReleaseEvent(const PositionInputData&, double) override {
        log.emplace_back("release");
        auto s = std::make_unique<Stroke>();
        s->setWidth(2);
        s->addPoint(start);
        s->addPoint(end);
        xoj::undo::insertAsStep(*control->getDocument(), *control->getUndoRedoHandler(), page,
                                *page->getSelectedLayer(), std::move(s));
        page->firePageChanged();
        if (kept == Persistence::NONE) {
            pool->dispatchAndClear(box());
            drawingPreview.show(nullptr);
        }
    }
    void onSequenceCancelEvent() override {
        log.emplace_back("cancel");
        pool->dispatchAndClear(box());
        drawingPreview.show(nullptr);
    }
    void onButtonDoublePressEvent(const PositionInputData&, double) override {}
    bool onKeyPressEvent(const KeyEvent&) override { return false; }
    bool onKeyReleaseEvent(const KeyEvent&) override { return false; }

    std::unique_ptr<xoj::view::OverlayView> createView(xoj::view::Repaintable* parent) const override {
        if (previewKind == StampPreview::DRAWING) {
            return drawingPreview.createView(*this, parent);
        }
        return std::make_unique<StampView>(*this, parent);
    }

    Range box() const {
        Range r(start.x, start.y);
        r.addPoint(end.x, end.y);
        return r;
    }

    std::shared_ptr<xoj::util::DispatchPool<StampView>> pool = std::make_shared<xoj::util::DispatchPool<StampView>>();

private:
    void showDrawing() {
        if (previewKind != StampPreview::DRAWING) {
            return;
        }
        const Range r = box();
        DrawingItem item;
        item.path = {PathStep::move(r.minX, r.minY), PathStep::line(r.maxX, r.minY), PathStep::line(r.maxX, r.maxY),
                     PathStep::line(r.minX, r.maxY), PathStep::close()};
        item.fill = Color{255, 0, 0};
        Drawing::Problem problem;
        drawingPreview.show(Drawing::make({item}, problem));
    }

    Log& log;
    Persistence kept;
    StampPreview previewKind;
    xoj::view::DrawingPreview drawingPreview;
    Point start;
    Point end;
};

inline StampView::StampView(const StampHandler& handler, xoj::view::Repaintable* parent):
        OverlayView(parent), handler(handler) {
    registerToPool(handler.pool);
}

inline Range StampView::getOverlayBounds() const { return handler.box(); }

inline void StampView::draw(cairo_t* cr) const {
    xoj::util::CairoSaveGuard saveGuard(cr);
    const Range r = handler.box();
    cairo_set_source_rgb(cr, 1, 0, 0);
    cairo_rectangle(cr, r.minX, r.minY, r.getWidth(), r.getHeight());
    cairo_fill(cr);
}

inline bool StampView::isViewOf(const OverlayBase* overlay) const { return overlay == &handler; }

inline constexpr const char* STAMP_ID = "test.stamp";

class StampTool: public xoj::canvastool::CanvasTool {
public:
    explicit StampTool(Log& log, const char* id = STAMP_ID, const char* name = "Stamp",
                       InputHandler::Persistence kept = InputHandler::Persistence::NONE,
                       StampPreview preview = StampPreview::OWN_VIEW):
            CanvasTool(id, spec_(name)), log(log), kept(kept), previewKind(preview) {}

    std::unique_ptr<InputHandler> createGesture(const xoj::canvastool::GestureContext& c) const override {
        return std::make_unique<StampHandler>(&c.control, c.page, log, kept, previewKind);
    }

private:
    static xoj::tool::ToolSpec spec_(const char* name) {
        xoj::tool::ToolSpec spec;
        spec.displayName = name;
        spec.requiresClearedSelection = true;
        spec.capabilities = TOOL_CAP_COLOR | TOOL_CAP_SIZE;
        return spec;
    }
    Log& log;
    InputHandler::Persistence kept;
    StampPreview previewKind;
};

}  // namespace xoj::test
