/*
 * Xournal++
 *
 * Pointer, pen, touch, hover and zoom input for a drawing area
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>     // for uint64_t
#include <deque>       // for deque
#include <functional>  // for function
#include <memory>      // for shared_ptr
#include <optional>    // for optional
#include <string>      // for string
#include <unordered_map>
#include <unordered_set>

#include <gtk/gtk.h>  // for GtkWidget, GtkEventController, GtkGesture

#include "util/Point.h"             // for Point
#include "util/raii/AliveFlag.h"    // for AliveFlag
#include "util/raii/GSourceURef.h"  // for GSourceURef

#include "AreaPainter.h"  // for AreaDevice, AreaEvent, AreaHandler, AreaLook, AreaPainter

class Drawing;

namespace xoj::blocks {

/// What AreaInput needs from the widget that owns it
struct AreaInputHost {
    std::function<std::shared_ptr<const AreaPainter>()> painter;
    std::function<AreaLook()> look;
    std::function<std::string&()> lastError;
    std::function<void(std::shared_ptr<const Drawing>)> setOverlay;
    std::function<void()> clearOverlay;
    std::function<uint64_t()> redrawSerial;
    std::function<void()> markHoverRedraw;
};

/**
 * Translates GTK gestures and controllers on a drawing area into AreaEvents. No callback runs inside a GTK event:
 * discrete events (press, release, cancel) run from the main loop in order, while move, hover and zoom are bundled to
 * at most one call per frame. Attaches no controllers for an area without handlers.
 */
class AreaInput final {
public:
    AreaInput(GtkWidget* widget, AreaInputHost host);
    ~AreaInput();

    AreaInput(const AreaInput&) = delete;
    AreaInput& operator=(const AreaInput&) = delete;

    /// Attaches or detaches controllers to match the current painter's handlers
    void sync();
    /// Called when the widget leaves the screen: cancels an active drag and stops pending frame work
    void unmapped();
    /// Called after a drawing succeeds: re-runs hover if the pointer is inside and hover did not ask for this draw
    void afterDraw(bool fromHover);
    /// Cancels an active drag (e.g. Escape, a second finger, loss of window/block, or app locked)
    void cancelActiveDrag();

    bool isDragging() const { return dragging; }

    /// For tests where no touchscreen/touchpad/XTest hardware is present
    void simulatePinchBegin(double cx, double cy);
    void simulatePinchChange(double scale, double cx, double cy);
    void simulatePinchEnd();
    bool simulateWheel(double dy, bool ctrl, double x, double y);

private:
    struct Queued {
        AreaHandler handler;
        uint64_t dragId = 0;
        AreaEvent event;
        std::shared_ptr<const AreaPainter> cancelPainter;  ///< Set when cancel outlives the current painter
    };
    struct PendingMove {
        uint64_t dragId = 0;
        AreaEvent event;
    };

    void ensureDragControllers(bool need);
    void ensureMotionController(bool need);
    void ensureScrollController(bool need);
    void ensureZoomController(bool need);
    void attachDragGuards();
    void detachDragGuards();

    void onPressed(GtkGestureClick* gesture, gint nPress, gdouble x, gdouble y);
    void onDragUpdate(GtkGestureDrag* gesture, gdouble offsetX, gdouble offsetY);
    void onDragEnd(GtkGestureDrag* gesture, gdouble offsetX, gdouble offsetY);
    void onReleased(GtkEventController* ctrl, double x, double y);
    void onGestureCancel(GtkGesture* gesture, GdkEventSequence* seq);
    void cancelDrag(bool resetControllers, std::shared_ptr<const AreaPainter> overridePainter = nullptr);

    void onEnterOrMotion(GtkEventControllerMotion* ctrl, double x, double y);
    void onLeave();
    bool handleWheel(double dy, bool ctrl, double x, double y, bool surfaceUnits);
    gboolean onScroll(GtkEventControllerScroll* scroll, gdouble dx, gdouble dy);
    void applyZoomDelta(double scale, double cx, double cy, double dx, double dy);
    bool beginPinch(double cx, double cy, double initialScale = 1.0);
    void updatePinch(double scale, double cx, double cy, std::optional<xoj::util::Point<double>> explicitDelta = {});
    void endPinch();
    void onZoomBegin(GtkGesture* gesture);
    void onZoomChange(GtkGestureZoom* zoom, gdouble scale);
    void onZoomEnd(GtkGesture* gesture);

    void enqueueMove(uint64_t dragId, const AreaEvent& event);
    void scheduleQueue();
    void runNextQueued();
    void dispatchQueued(const Queued& item);
    void requestFrame();
    void onFrame();

    void dispatchPress(uint64_t dragId, const AreaEvent& event);
    void dispatchMove(uint64_t dragId, const AreaEvent& event);
    void dispatchRelease(uint64_t dragId, const AreaEvent& event);
    void dispatchCancel(uint64_t dragId, const std::shared_ptr<const AreaPainter>& overridePainter);
    void dispatchHover(const AreaEvent& event);
    void dispatchZoom(const AreaEvent& event);

    void noteCallResult(const std::shared_ptr<const AreaPainter>& painter, const AreaCallResult& res, bool pointerDown);
    void flushPendingError(const std::shared_ptr<const AreaPainter>& painter);
    void scheduleRehover();
    void drainUnfinishedDrags();
    void queueCancelStandalone(std::shared_ptr<const AreaPainter> painter, std::shared_ptr<const void> dragData,
                               AreaLook look);

    AreaEvent makePointerEvent(GtkEventController* ctrl, double x, double y, AreaDevice fallbackDevice) const;
    xoj::util::Point<double> eventPosition(GdkEvent* ev) const;

    GtkWidget* const widget;
    AreaInputHost host;

    // Owned by `widget` while attached; removed in sync() / ~AreaInput()
    GtkGesture* click = nullptr;
    GtkGesture* drag = nullptr;
    GtkGesture* zoom = nullptr;
    GtkEventController* motion = nullptr;
    GtkEventController* scroll = nullptr;

    // Attached to the toplevel only while a drag is in progress
    GtkWidget* dragRoot = nullptr;
    GtkEventController* escapeController = nullptr;
    gulong activeSignal = 0;

    bool dragging = false;
    uint64_t nextDragId = 0;
    uint64_t liveDragId = 0;
    xoj::util::Point<double> dragStart{};
    int dragClicks = 1;
    AreaDevice dragDevice = AreaDevice::MOUSE;
    GdkEventSequence* dragSequence = nullptr;
    std::shared_ptr<const AreaPainter> dragPainter;

    bool pointerInside = false;
    xoj::util::Point<double> lastPointer{};
    AreaDevice lastPointerDevice = AreaDevice::MOUSE;
    AreaEvent lastHoverEvent{};

    bool zoomActive = false;
    double lastZoomScale = 1.0;
    xoj::util::Point<double> lastZoomCenter{};

    std::deque<Queued> queue;
    std::unordered_map<uint64_t, std::shared_ptr<const void>> dragTables;  ///< `g` per active drag, survives setContent
    std::unordered_set<uint64_t> failedDrags;
    std::optional<PendingMove> pendingMove;
    std::optional<AreaEvent> pendingHover;
    std::optional<AreaEvent> pendingZoom;
    std::string pendingError;

    xoj::util::GSourceURef queueSource;
    guint frameTick = 0;
    bool waitingForFree = false;
    xoj::util::AliveFlag alive;
};

}  // namespace xoj::blocks
