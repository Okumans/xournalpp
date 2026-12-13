/*
 * Xournal++
 *
 * Native GTK4 EventController & Gesture input pipeline coordinator.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>
#include <memory>  // for unique_ptr
#include <optional>
#include <set>     // for set
#include <string>  // for string
#include <vector>  // for vector

#include <gdk/gdk.h>  // for GdkEvent, GdkModifierType
#include <glib.h>     // for guint, guint32
#include <gtk/gtk.h>  // for GtkWidget, GtkEventController, GtkGesture

#include "gui/widgets/XournalWidget.h"  // for GtkXournal
#include "util/Point.h"                 // for Point
#include "util/raii/GObjectSPtr.h"

#include "InputEvents.h"
#include "ScrollStepAccumulator.h"

class GeometryToolInputHandler;
class KeyboardInputHandler;
class MouseInputHandler;
class ScrollHandling;
class Settings;
class StylusInputHandler;
class ToolHandler;
class TouchDrawingInputHandler;
class TouchInputHandler;
class XournalView;
class DeviceTestingArea;
class HandRecognition;

class InputContext final {

private:
    XournalView* view;
    ScrollHandling* scrollHandling;
    Settings* settings;

    std::unique_ptr<StylusInputHandler> stylusHandler;
    std::unique_ptr<MouseInputHandler> mouseHandler;
    std::unique_ptr<TouchDrawingInputHandler> touchDrawingHandler;
    std::unique_ptr<KeyboardInputHandler> keyboardHandler;
    std::unique_ptr<TouchInputHandler> touchHandler;
    std::unique_ptr<GeometryToolInputHandler> geometryToolInputHandler;

    /**
     * Helper class for Touch specific fixes
     */
    std::unique_ptr<HandRecognition> handRecognition;

    GtkWidget* widget = nullptr;
    std::vector<xoj::util::GObjectSPtr<GtkEventController>> controllers;

    // Native GTK4 gesture references (owned by `widget` while attached)
    GtkGesture* stylusGesture = nullptr;
    GtkGesture* mouseClickGesture = nullptr;
    GtkGesture* mouseDragGesture = nullptr;
    GtkGesture* touchZoomGesture = nullptr;
    GtkGesture* touchDragGesture = nullptr;
    GtkGesture* geomMouseDragGesture = nullptr;
    GtkGesture* geomTouchDragGesture = nullptr;
    GtkGesture* geomTouchZoomGesture = nullptr;
    GtkGesture* geomTouchRotateGesture = nullptr;

    // Optional debug/testing GdkEvent logger (used by DeviceTestingArea)
    std::optional<std::function<void(GdkEvent*)>> logFunction;
    GdkEvent* lastLoggedEvent = nullptr;

    // Tracked pointer & active gesture state
    xoj::util::Point<double> lastPointerPos{20.0, 20.0};
    xoj::util::Point<double> mouseDragStart{0.0, 0.0};
    xoj::util::Point<double> touchDragStart{0.0, 0.0};
    GdkEventSequence* touchDragSequence = nullptr;
    GdkEventSequence* activeMouseSequence = nullptr;  ///< Touch sequence of a touchscreen mapped to mouse/pen (or null)
    xoj::util::Point<double> geomMouseDragStart{0.0, 0.0};
    xoj::util::Point<double> geomTouchDragStart{0.0, 0.0};

    xoj::util::GObjectSPtr<GdkDevice> activeMouseDevice;
    guint activeMouseButton = 0;

    /// True from the first stylus button/tip press until the last one is released (or the gesture is cancelled)
    bool stylusDown = false;
    guint activeStylusButton = 0;
    /// Bitmask (1 << button) of the stylus tip/barrel buttons currently held
    guint32 stylusButtonsHeld = 0;
    guint32 lastStylusTapTime = 0;
    xoj::util::Point<double> lastStylusTapPos{0.0, 0.0};
    int stylusTapCount = 0;

    bool geomStylusActive = false;
    bool geomMouseActive = false;
    bool geomTouchActive = false;

    /// Key controller sits on the toplevel (capture phase), which may only exist after the canvas is rooted
    GtkEventController* keyController = nullptr;

    /// Ctrl+scroll zoom accumulator (in zoom steps)
    ScrollStepAccumulator zoomScrollAccumulator;

    std::set<std::string> knownDevices;

public:
    enum DeviceType {
        MOUSE,
        STYLUS,
        TOUCHSCREEN,
    };

public:
    InputContext(XournalView* view, ScrollHandling* scrollHandling);
    ~InputContext();

    /// Make an input context for testing purposes
    InputContext(Settings* settings, DeviceTestingArea& testing);

private:
    void addController(GtkEventController* controller, GtkWidget* target = nullptr);
    xoj::util::Point<double> getScrollOffset() const;
    void recordKnownDevice(GdkDevice* device);
    void maybeLogCurrentEvent(GtkEventController* controller);
    void printDebug(GdkEvent* event);
    void cancelActiveTouchGestures();

    InputEvent makeInputEvent(GtkEventController* controller, InputEventType type, double x, double y,
                              GdkDevice* device, GdkDeviceTool* tool, guint button,
                              GdkEventSequence* sequence = nullptr) const;
    void dispatchMotion(GtkEventController* controller, InputEvent event,
                        const std::function<void(const InputEvent&)>& dispatch) const;
    bool dispatchStylusEvent(InputEvent const& event);
    bool dispatchMouseEvent(InputEvent const& event);

    static bool isStylusEvent(GtkEventController* controller);
    static bool isTouchEvent(GtkEventController* controller);
    /// Touch event from a device configured as touchscreen (handled by the touch gestures, not the pointer ones)
    bool isTouchscreenClassEvent(GtkEventController* controller) const;
    static bool isGestureActive(GtkGesture* gesture);
    void updateKeyControllerRoot();
    static bool isTouchpadEvent(GtkEventController* controller);

    // Native controller setup helpers
    void setupGeometryToolControllers();
    void setupStylusController();
    void setupMouseControllers();
    void finishMouseGesture(GtkEventController* controller, xoj::util::Point<double> position, bool cancelled = false);
    void setupTouchControllers();
    void setupScrollController();
    void setupKeyboardAndFocusControllers(bool connectKeyboardHandler);

public:
    /**
     * Connect the native GTK4 input controllers to the widget to receive events
     *
     * If logfunction is provided, it will be called on all the received events
     */
    void connect(GtkWidget* widget, bool connectKeyboardHandler = true,
                 std::optional<std::function<void(GdkEvent*)>> logfunction = std::nullopt);
    void disconnect();

    GtkXournal* getXournal() const;
    XournalView* getView() const;
    ToolHandler* getToolHandler() const;
    Settings* getSettings() const;
    HandRecognition* getHandRecognition() const;
    ScrollHandling* getScrollHandling() const;
    xoj::util::Point<double> getLastPointerPosition() const;
    void setGeometryToolInputHandler(std::unique_ptr<GeometryToolInputHandler> handler);
    GeometryToolInputHandler* getGeometryToolInputHandler() const;
    void resetGeometryToolInputHandler();

    void focusWidget();
    void blockDevice(DeviceType deviceType);
    void unblockDevice(DeviceType deviceType);
    bool isBlocked(DeviceType deviceType);
};
