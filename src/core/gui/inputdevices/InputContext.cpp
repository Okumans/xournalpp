//
// Created by ulrich on 06.04.19.
// Native GTK4 EventController & Gesture rewrite.
//

#include "InputContext.h"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <string>

#include <glib-object.h>

#include "control/Control.h"                            // for Control
#include "control/DeviceListHelper.h"                   // for InputDevice
#include "control/settings/Settings.h"                  // for Settings
#include "control/zoom/ZoomControl.h"                   // for ZoomControl
#include "gui/XournalView.h"                            // for XournalView
#include "gui/dialog/DeviceTestingArea.h"               // for DeviceTestingArea
#include "gui/inputdevices/GeometryToolInputHandler.h"  // for GeometryToolInputHandler
#include "gui/inputdevices/HandRecognition.h"           // for HandRecognition
#include "gui/inputdevices/KeyboardInputHandler.h"      // for KeyboardInputHandler
#include "gui/inputdevices/MouseInputHandler.h"         // for MouseInputHandler
#include "gui/inputdevices/StylusInputHandler.h"        // for StylusInputHandler
#include "gui/inputdevices/TouchDrawingInputHandler.h"  // for TouchDrawingInputHandler
#include "gui/inputdevices/TouchInputHandler.h"         // for TouchInputHandler
#include "util/Assert.h"                                // for xoj_assert

#include "InputEvents.h"   // for InputEvent
#include "config-debug.h"  // for DEBUG_INPUT

#ifdef DEBUG_INPUT
#include "PrintEvent.h"
#endif

namespace {

KeyEvent buildKeyEvent(GtkEventControllerKey* self, guint keyval, GdkModifierType state) {
    GdkEvent* gdkEvent = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(self));
    GdkModifierType consumed = gdkEvent ? gdk_key_event_get_consumed_modifiers(gdkEvent) : static_cast<GdkModifierType>(0);
    KeyEvent e{};
    e.keyval = keyval;
    e.state = static_cast<GdkModifierType>(state & gtk_accelerator_get_default_mod_mask() & ~consumed);
    e.sourceEvent = gdkEvent;
    return e;
}

gboolean keyPressedCallback(GtkEventControllerKey* self, guint keyval, guint /*keycode*/, GdkModifierType state,
                            gpointer d) {
    return static_cast<KeyboardInputHandler*>(d)->keyPressed(buildKeyEvent(self, keyval, state));
}

void keyReleasedCallback(GtkEventControllerKey* self, guint keyval, guint /*keycode*/, GdkModifierType state,
                         gpointer d) {
    static_cast<KeyboardInputHandler*>(d)->keyReleased(buildKeyEvent(self, keyval, state));
}

}  // namespace

InputContext::InputContext(XournalView* view, ScrollHandling* scrollHandling):
        view(view),
        scrollHandling(scrollHandling),
        settings(view->getControl()->getSettings()),
        stylusHandler(std::make_unique<StylusInputHandler>(this)),
        mouseHandler(std::make_unique<MouseInputHandler>(this)),
        touchDrawingHandler(std::make_unique<TouchDrawingInputHandler>(this)),
        keyboardHandler(std::make_unique<KeyboardInputHandler>(this)),
        touchHandler(std::make_unique<TouchInputHandler>(this)),
        handRecognition(std::make_unique<HandRecognition>(this)) {
    for (const InputDevice& savedDevices: this->view->getControl()->getSettings()->getKnownInputDevices()) {
        this->knownDevices.insert(savedDevices.getName());
    }
}

InputContext::InputContext(Settings* settings, DeviceTestingArea& testing):
        view(nullptr),
        scrollHandling(nullptr),
        settings(settings),
        stylusHandler(std::make_unique<TestingHandler<StylusInputHandler>>(this, DeviceTestingArea::HandlerType::STYLUS,
                                                                           testing)),
        mouseHandler(std::make_unique<TestingHandler<MouseInputHandler>>(this, DeviceTestingArea::HandlerType::MOUSE,
                                                                         testing)),
        touchHandler(std::make_unique<TestingHandler<TouchInputHandler>>(this, DeviceTestingArea::HandlerType::TOUCH,
                                                                         testing)),
        handRecognition(std::make_unique<HandRecognition>(this)) {
    for (const InputDevice& savedDevices: settings->getKnownInputDevices()) {
        this->knownDevices.insert(savedDevices.getName());
    }
}

InputContext::~InputContext() {
    // Destructor is called in xournal_widget_dispose, so detach all controllers to prevent callbacks into freed memory.
    if (this->widget) {
        for (GtkEventController* ctrl: this->controllers) {
            gtk_widget_remove_controller(this->widget, ctrl);
        }
    }
    this->controllers.clear();
}

void InputContext::addController(GtkEventController* controller) {
    this->controllers.push_back(controller);
    gtk_widget_add_controller(this->widget, controller);
}

auto InputContext::getScrollOffset() const -> xoj::util::Point<double> {
    if (!this->view) {
        return {0.0, 0.0};
    }
    GtkXournal* xournal = GTK_XOURNAL(this->view->getWidget());
    return {gtk_adjustment_get_value(xournal->hadjustment), gtk_adjustment_get_value(xournal->vadjustment)};
}

void InputContext::recordKnownDevice(GdkDevice* device) {
    if (!device) {
        return;
    }
    const GdkInputSource inputSource = gdk_device_get_source(device);
    if (inputSource == GDK_SOURCE_KEYBOARD) {
        return;
    }
    const char* name = gdk_device_get_name(device);
    if (!name || !*name) {
        return;
    }
    if (this->knownDevices.find(name) == this->knownDevices.end()) {
        this->knownDevices.insert(name);
        this->getSettings()->transactionStart();
        auto deviceClassOption = this->getSettings()->getDeviceClassForDevice(std::string(name), inputSource);
        this->getSettings()->setDeviceClassForDevice(device, deviceClassOption);
        this->getSettings()->transactionEnd();
    }
}

void InputContext::maybeLogCurrentEvent(GtkEventController* controller) {
    GdkEvent* ev = gtk_event_controller_get_current_event(controller);
    if (!ev || ev == this->lastLoggedEvent) {
        return;
    }
    this->lastLoggedEvent = ev;
    printDebug(ev);
    if (this->logFunction) {
        (*this->logFunction)(ev);
    }
}

void InputContext::cancelActiveTouchGestures() {
    auto denyAndReset = [](GtkGesture* gesture) {
        if (!gesture) {
            return;
        }
        gtk_gesture_set_state(gesture, GTK_EVENT_SEQUENCE_DENIED);
        gtk_event_controller_reset(GTK_EVENT_CONTROLLER(gesture));
    };
    denyAndReset(this->touchZoomGesture);
    denyAndReset(this->touchDragGesture);
    denyAndReset(this->geomTouchZoomGesture);
    denyAndReset(this->geomTouchRotateGesture);
    denyAndReset(this->geomTouchDragGesture);
    this->geomTouchActive = false;
}

bool InputContext::isStylusEvent(GtkEventController* controller) {
    GdkEvent* ev = gtk_event_controller_get_current_event(controller);
    if (ev && gdk_event_get_device_tool(ev) != nullptr) {
        return true;
    }
    GdkDevice* dev = gtk_event_controller_get_current_event_device(controller);
    return dev && gdk_device_get_source(dev) == GDK_SOURCE_PEN;
}

bool InputContext::isTouchEvent(GtkEventController* controller) {
    GdkEvent* ev = gtk_event_controller_get_current_event(controller);
    if (ev) {
        const GdkEventType type = gdk_event_get_event_type(ev);
        if (type == GDK_TOUCH_BEGIN || type == GDK_TOUCH_UPDATE || type == GDK_TOUCH_END || type == GDK_TOUCH_CANCEL) {
            return true;
        }
        if (gdk_event_get_pointer_emulated(ev)) {
            return true;
        }
    }
    GdkDevice* dev = gtk_event_controller_get_current_event_device(controller);
    return dev && gdk_device_get_source(dev) == GDK_SOURCE_TOUCHSCREEN;
}

bool InputContext::isTouchpadEvent(GtkEventController* controller) {
    GdkEvent* ev = gtk_event_controller_get_current_event(controller);
    if (ev) {
        const GdkEventType type = gdk_event_get_event_type(ev);
        if (type == GDK_TOUCHPAD_PINCH || type == GDK_TOUCHPAD_SWIPE || type == GDK_TOUCHPAD_HOLD) {
            return true;
        }
    }
    GdkDevice* dev = gtk_event_controller_get_current_event_device(controller);
    return dev && gdk_device_get_source(dev) == GDK_SOURCE_TOUCHPAD;
}

InputEvent InputContext::makeInputEvent(GtkEventController* controller, InputEventType type, double x, double y,
                                        GdkDevice* device, GdkDeviceTool* tool, guint button, double pressure,
                                        GdkEventSequence* sequence) const {
    InputEvent ev{};
    ev.type = type;
    ev.device = device;
    ev.deviceClass = InputEvents::translateDeviceType(device, tool, this->settings);
    ev.deviceName = device ? gdk_device_get_name(device) : "";
    ev.deviceId = DeviceId(device);
    ev.absolute = {x, y};
    ev.relative = ev.absolute + getScrollOffset();
    ev.button = button;
    ev.state = gtk_event_controller_get_current_event_state(controller);
    ev.pressure = pressure;
    ev.sequence = sequence;
    ev.timestamp = gtk_event_controller_get_current_event_time(controller);
    return ev;
}

bool InputContext::dispatchStylusEvent(InputEvent const& event) {
    if (event.deviceClass == INPUT_DEVICE_IGNORE) {
        return true;
    }
    if (event.deviceClass == INPUT_DEVICE_MOUSE) {
        return this->mouseHandler->handle(event);
    }
    if (event.deviceClass == INPUT_DEVICE_TOUCHSCREEN) {
        if (this->getSettings()->getTouchDrawingEnabled() && this->touchDrawingHandler) {
            return this->touchDrawingHandler->handle(event) || this->touchHandler->handle(event);
        }
        return this->touchHandler->handle(event);
    }
    return this->stylusHandler->handle(event);
}

bool InputContext::dispatchMouseEvent(InputEvent const& event) {
    if (event.deviceClass == INPUT_DEVICE_IGNORE) {
        return true;
    }
    if (event.deviceClass == INPUT_DEVICE_PEN || event.deviceClass == INPUT_DEVICE_ERASER) {
        return this->stylusHandler->handle(event);
    }
    if (event.deviceClass == INPUT_DEVICE_TOUCHSCREEN) {
        if (this->getSettings()->getTouchDrawingEnabled() && this->touchDrawingHandler) {
            return this->touchDrawingHandler->handle(event) || this->touchHandler->handle(event);
        }
        return this->touchHandler->handle(event);
    }
    return this->mouseHandler->handle(event);
}

void InputContext::connect(GtkWidget* pWidget, bool connectKeyboardHandler,
                           std::optional<std::function<void(GdkEvent*)>> logfunction) {
    xoj_assert(!this->widget && pWidget);
    this->widget = pWidget;
    this->logFunction = std::move(logfunction);

    setupKeyboardAndFocusControllers(connectKeyboardHandler);
    if (this->view) {
        setupGeometryToolControllers();
    }
    setupStylusController();
    setupMouseControllers();
    setupTouchControllers();
    setupScrollController();
}

void InputContext::setupKeyboardAndFocusControllers(bool connectKeyboardHandler) {
    if (connectKeyboardHandler && this->keyboardHandler) {
        GtkEventController* keyCtrl = gtk_event_controller_key_new();
        g_signal_connect(keyCtrl, "key-pressed", G_CALLBACK(keyPressedCallback), this->keyboardHandler.get());
        g_signal_connect(keyCtrl, "key-released", G_CALLBACK(keyReleasedCallback), this->keyboardHandler.get());
        addController(keyCtrl);
    }

    GtkEventController* focusCtrl = gtk_event_controller_focus_new();
    g_signal_connect(focusCtrl, "leave", G_CALLBACK((+[](GtkEventControllerFocus*, gpointer data) {
                         if (auto* v = static_cast<InputContext*>(data)->getView()) {
                             v->releaseSpacePan();
                         }
                     })),
                     this);
    addController(focusCtrl);
}

void InputContext::setupGeometryToolControllers() {
    // 1. Capture-phase stylus gesture for drawing along setsquare/compass edges or dragging with hand tool
    this->geomStylusGesture = gtk_gesture_stylus_new();
    gtk_gesture_stylus_set_stylus_only(GTK_GESTURE_STYLUS(this->geomStylusGesture), true);
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(this->geomStylusGesture), GTK_PHASE_CAPTURE);

    g_signal_connect(
            this->geomStylusGesture, "down", G_CALLBACK((+[](GtkGestureStylus* stylus, gdouble x, gdouble y, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                if (!self->geometryToolInputHandler) {
                    gtk_gesture_set_state(GTK_GESTURE(stylus), GTK_EVENT_SEQUENCE_DENIED);
                    return;
                }
                auto* ctrl = GTK_EVENT_CONTROLLER(stylus);
                GdkEvent* gdkEv = gtk_event_controller_get_current_event(ctrl);
                GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl);
                GdkDeviceTool* tool = gtk_gesture_stylus_get_device_tool(stylus);
                if (!tool && gdkEv) {
                    tool = gdk_event_get_device_tool(gdkEv);
                }
                guint button = (gdkEv && gdk_event_get_event_type(gdkEv) == GDK_BUTTON_PRESS) ?
                                       gdk_button_event_get_button(gdkEv) :
                                       gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(stylus));
                if (button == 0) {
                    button = 1;
                }
                double pressure = Point::NO_PRESSURE;
                if (!gtk_gesture_stylus_get_axis(stylus, GDK_AXIS_PRESSURE, &pressure)) {
                    pressure = Point::NO_PRESSURE;
                }
                InputEvent ev = self->makeInputEvent(ctrl, BUTTON_PRESS_EVENT, x, y, dev, tool, button, pressure);
                if (self->geometryToolInputHandler->handle(ev)) {
                    self->handRecognition->event(ev.deviceClass);
                    self->cancelActiveTouchGestures();
                    self->geomStylusActive = true;
                    gtk_gesture_set_state(GTK_GESTURE(stylus), GTK_EVENT_SEQUENCE_CLAIMED);
                } else {
                    self->geomStylusActive = false;
                    gtk_gesture_set_state(GTK_GESTURE(stylus), GTK_EVENT_SEQUENCE_DENIED);
                }
            })),
            this);

    g_signal_connect(
            this->geomStylusGesture, "motion",
            G_CALLBACK((+[](GtkGestureStylus* stylus, gdouble x, gdouble y, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                if (!self->geomStylusActive || !self->geometryToolInputHandler) {
                    return;
                }
                auto* ctrl = GTK_EVENT_CONTROLLER(stylus);
                GdkEvent* gdkEv = gtk_event_controller_get_current_event(ctrl);
                GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl);
                GdkDeviceTool* tool = gtk_gesture_stylus_get_device_tool(stylus);
                if (!tool && gdkEv) {
                    tool = gdk_event_get_device_tool(gdkEv);
                }
                double pressure = Point::NO_PRESSURE;
                if (!gtk_gesture_stylus_get_axis(stylus, GDK_AXIS_PRESSURE, &pressure)) {
                    pressure = Point::NO_PRESSURE;
                }
                InputEvent ev = self->makeInputEvent(ctrl, MOTION_EVENT, x, y, dev, tool, 0, pressure);
                self->geometryToolInputHandler->handle(ev);
            })),
            this);

    g_signal_connect(
            this->geomStylusGesture, "up", G_CALLBACK((+[](GtkGestureStylus* stylus, gdouble x, gdouble y, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                if (!self->geomStylusActive || !self->geometryToolInputHandler) {
                    self->geomStylusActive = false;
                    return;
                }
                auto* ctrl = GTK_EVENT_CONTROLLER(stylus);
                GdkEvent* gdkEv = gtk_event_controller_get_current_event(ctrl);
                GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl);
                GdkDeviceTool* tool = gtk_gesture_stylus_get_device_tool(stylus);
                if (!tool && gdkEv) {
                    tool = gdk_event_get_device_tool(gdkEv);
                }
                guint button = (gdkEv && gdk_event_get_event_type(gdkEv) == GDK_BUTTON_RELEASE) ?
                                       gdk_button_event_get_button(gdkEv) :
                                       1;
                InputEvent ev = self->makeInputEvent(ctrl, BUTTON_RELEASE_EVENT, x, y, dev, tool, button,
                                                     Point::NO_PRESSURE);
                self->geometryToolInputHandler->handle(ev);
                self->geomStylusActive = false;
            })),
            this);

    g_signal_connect(this->geomStylusGesture, "cancel", G_CALLBACK((+[](GtkGesture*, GdkEventSequence*, gpointer d) {
                         static_cast<InputContext*>(d)->geomStylusActive = false;
                     })),
                     this);

    addController(GTK_EVENT_CONTROLLER(this->geomStylusGesture));

    // 2. Capture-phase mouse drag gesture for drawing along setsquare/compass edges or dragging with hand tool
    this->geomMouseDragGesture = gtk_gesture_drag_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(this->geomMouseDragGesture), 0);
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(this->geomMouseDragGesture), GTK_PHASE_CAPTURE);

    g_signal_connect(
            this->geomMouseDragGesture, "drag-begin",
            G_CALLBACK((+[](GtkGestureDrag* drag, gdouble startX, gdouble startY, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                auto* ctrl = GTK_EVENT_CONTROLLER(drag);
                if (!self->geometryToolInputHandler || isStylusEvent(ctrl) || isTouchEvent(ctrl)) {
                    gtk_gesture_set_state(GTK_GESTURE(drag), GTK_EVENT_SEQUENCE_DENIED);
                    return;
                }
                GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl);
                guint button = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(drag));
                InputEvent ev = self->makeInputEvent(ctrl, BUTTON_PRESS_EVENT, startX, startY, dev, nullptr, button,
                                                     Point::NO_PRESSURE);
                if (self->geometryToolInputHandler->handle(ev)) {
                    self->geomMouseActive = true;
                    self->geomMouseDragStart = {startX, startY};
                    gtk_gesture_set_state(GTK_GESTURE(drag), GTK_EVENT_SEQUENCE_CLAIMED);
                } else {
                    self->geomMouseActive = false;
                    gtk_gesture_set_state(GTK_GESTURE(drag), GTK_EVENT_SEQUENCE_DENIED);
                }
            })),
            this);

    g_signal_connect(
            this->geomMouseDragGesture, "drag-update",
            G_CALLBACK((+[](GtkGestureDrag* drag, gdouble offsetX, gdouble offsetY, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                if (!self->geomMouseActive || !self->geometryToolInputHandler) {
                    return;
                }
                auto* ctrl = GTK_EVENT_CONTROLLER(drag);
                GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl);
                const double x = self->geomMouseDragStart.x + offsetX;
                const double y = self->geomMouseDragStart.y + offsetY;
                InputEvent ev = self->makeInputEvent(ctrl, MOTION_EVENT, x, y, dev, nullptr, 0, Point::NO_PRESSURE);
                self->geometryToolInputHandler->handle(ev);
            })),
            this);

    g_signal_connect(
            this->geomMouseDragGesture, "drag-end",
            G_CALLBACK((+[](GtkGestureDrag* drag, gdouble offsetX, gdouble offsetY, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                if (!self->geomMouseActive || !self->geometryToolInputHandler) {
                    self->geomMouseActive = false;
                    return;
                }
                auto* ctrl = GTK_EVENT_CONTROLLER(drag);
                GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl);
                guint button = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(drag));
                const double x = self->geomMouseDragStart.x + offsetX;
                const double y = self->geomMouseDragStart.y + offsetY;
                InputEvent ev = self->makeInputEvent(ctrl, BUTTON_RELEASE_EVENT, x, y, dev, nullptr, button,
                                                     Point::NO_PRESSURE);
                self->geometryToolInputHandler->handle(ev);
                self->geomMouseActive = false;
            })),
            this);

    g_signal_connect(this->geomMouseDragGesture, "cancel", G_CALLBACK((+[](GtkGesture*, GdkEventSequence*, gpointer d) {
                         static_cast<InputContext*>(d)->geomMouseActive = false;
                     })),
                     this);

    addController(GTK_EVENT_CONTROLLER(this->geomMouseDragGesture));

    // 3. Capture-phase touch gestures (Drag + Zoom + Rotate) for manipulating the geometry tool
    this->geomTouchDragGesture = gtk_gesture_drag_new();
    gtk_gesture_single_set_touch_only(GTK_GESTURE_SINGLE(this->geomTouchDragGesture), true);
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(this->geomTouchDragGesture), GTK_PHASE_CAPTURE);

    this->geomTouchZoomGesture = gtk_gesture_zoom_new();
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(this->geomTouchZoomGesture), GTK_PHASE_CAPTURE);

    this->geomTouchRotateGesture = gtk_gesture_rotate_new();
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(this->geomTouchRotateGesture), GTK_PHASE_CAPTURE);

    gtk_gesture_group(this->geomTouchZoomGesture, this->geomTouchRotateGesture);
    gtk_gesture_group(this->geomTouchZoomGesture, this->geomTouchDragGesture);

    g_signal_connect(
            this->geomTouchDragGesture, "drag-begin",
            G_CALLBACK((+[](GtkGestureDrag* drag, gdouble startX, gdouble startY, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                auto* ctrl = GTK_EVENT_CONTROLLER(drag);
                if (!self->geometryToolInputHandler || !self->geometryToolInputHandler->canHandleTouch() ||
                    !isTouchEvent(ctrl) || isTouchpadEvent(ctrl) ||
                    !self->geometryToolInputHandler->isInsideTool({startX, startY})) {
                    gtk_gesture_set_state(GTK_GESTURE(drag), GTK_EVENT_SEQUENCE_DENIED);
                    return;
                }
                self->geomTouchActive = true;
                self->geomTouchDragStart = {startX, startY};
                gtk_gesture_set_state(GTK_GESTURE(drag), GTK_EVENT_SEQUENCE_CLAIMED);
                self->geometryToolInputHandler->onTouchPanBegin({startX, startY});
            })),
            this);

    g_signal_connect(
            this->geomTouchDragGesture, "drag-update",
            G_CALLBACK((+[](GtkGestureDrag*, gdouble offsetX, gdouble offsetY, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                if (!self->geomTouchActive || !self->geometryToolInputHandler ||
                    gtk_gesture_is_active(self->geomTouchZoomGesture)) {
                    return;
                }
                self->geometryToolInputHandler->onTouchPanUpdate(
                        {self->geomTouchDragStart.x + offsetX, self->geomTouchDragStart.y + offsetY});
            })),
            this);

    g_signal_connect(
            this->geomTouchDragGesture, "drag-end", G_CALLBACK((+[](GtkGestureDrag*, gdouble, gdouble, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                if (self->geometryToolInputHandler) {
                    self->geometryToolInputHandler->onTouchPanEnd();
                }
                if (!gtk_gesture_is_active(self->geomTouchZoomGesture)) {
                    self->geomTouchActive = false;
                }
            })),
            this);

    g_signal_connect(
            this->geomTouchDragGesture, "cancel", G_CALLBACK((+[](GtkGesture*, GdkEventSequence*, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                if (self->geometryToolInputHandler) {
                    self->geometryToolInputHandler->onTouchPanEnd();
                }
                if (!gtk_gesture_is_active(self->geomTouchZoomGesture)) {
                    self->geomTouchActive = false;
                }
            })),
            this);

    g_signal_connect(
            this->geomTouchZoomGesture, "begin",
            G_CALLBACK((+[](GtkGesture* gesture, GdkEventSequence* seq, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                auto* ctrl = GTK_EVENT_CONTROLLER(gesture);
                if (!self->geometryToolInputHandler || !self->geometryToolInputHandler->canHandleTouch() ||
                    !isTouchEvent(ctrl) || isTouchpadEvent(ctrl)) {
                    gtk_gesture_set_state(gesture, GTK_EVENT_SEQUENCE_DENIED);
                    return;
                }
                if (!self->geomTouchActive) {
                    double px = 0.0, py = 0.0;
                    if (!gtk_gesture_get_point(gesture, seq, &px, &py) ||
                        !self->geometryToolInputHandler->isInsideTool({px, py})) {
                        gtk_gesture_set_state(gesture, GTK_EVENT_SEQUENCE_DENIED);
                        return;
                    }
                    self->geomTouchActive = true;
                }
                if (gtk_gesture_is_active(gesture)) {
                    gtk_gesture_set_state(gesture, GTK_EVENT_SEQUENCE_CLAIMED);
                    double cx = 0.0, cy = 0.0;
                    if (gtk_gesture_get_bounding_box_center(gesture, &cx, &cy)) {
                        self->geometryToolInputHandler->onTouchTransformBegin({cx, cy});
                    }
                }
            })),
            this);

    g_signal_connect(
            this->geomTouchZoomGesture, "scale-changed",
            G_CALLBACK((+[](GtkGestureZoom* zoom, gdouble scale, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                if (!self->geomTouchActive || !self->geometryToolInputHandler) {
                    return;
                }
                double cx = 0.0, cy = 0.0;
                if (gtk_gesture_get_bounding_box_center(GTK_GESTURE(zoom), &cx, &cy)) {
                    self->geometryToolInputHandler->onTouchScaleUpdate(scale, {cx, cy});
                }
            })),
            this);

    g_signal_connect(
            this->geomTouchZoomGesture, "end", G_CALLBACK((+[](GtkGesture* gesture, GdkEventSequence*, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                if (self->geometryToolInputHandler && !gtk_gesture_is_active(gesture)) {
                    self->geometryToolInputHandler->onTouchTransformEnd();
                    if (!gtk_gesture_is_active(self->geomTouchDragGesture)) {
                        self->geomTouchActive = false;
                    }
                }
            })),
            this);

    g_signal_connect(
            this->geomTouchZoomGesture, "cancel", G_CALLBACK((+[](GtkGesture*, GdkEventSequence*, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                if (self->geometryToolInputHandler) {
                    self->geometryToolInputHandler->onTouchTransformEnd();
                }
                self->geomTouchActive = false;
            })),
            this);

    g_signal_connect(
            this->geomTouchRotateGesture, "angle-changed",
            G_CALLBACK((+[](GtkGestureRotate* rotate, gdouble /*angle*/, gdouble angleDelta, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                if (!self->geomTouchActive || !self->geometryToolInputHandler) {
                    return;
                }
                double cx = 0.0, cy = 0.0;
                if (!gtk_gesture_get_bounding_box_center(GTK_GESTURE(rotate), &cx, &cy)) {
                    return;
                }
                // Allow moving without accidental rotation unless the second finger is also inside the tool
                bool secondFingerInside = true;
                GList* sequences = gtk_gesture_get_sequences(GTK_GESTURE(rotate));
                if (sequences && sequences->next) {
                    auto* secondSeq = static_cast<GdkEventSequence*>(sequences->next->data);
                    double sx = 0.0, sy = 0.0;
                    if (gtk_gesture_get_point(GTK_GESTURE(rotate), secondSeq, &sx, &sy)) {
                        secondFingerInside = self->geometryToolInputHandler->isInsideTool({sx, sy});
                    }
                }
                g_list_free(sequences);
                self->geometryToolInputHandler->onTouchRotateUpdate(angleDelta, {cx, cy}, secondFingerInside);
            })),
            this);

    addController(GTK_EVENT_CONTROLLER(this->geomTouchDragGesture));
    addController(GTK_EVENT_CONTROLLER(this->geomTouchZoomGesture));
    addController(GTK_EVENT_CONTROLLER(this->geomTouchRotateGesture));
}

void InputContext::setupStylusController() {
    this->stylusGesture = gtk_gesture_stylus_new();
    gtk_gesture_stylus_set_stylus_only(GTK_GESTURE_STYLUS(this->stylusGesture), true);

    // Proximity / Hovering
    g_signal_connect(
            this->stylusGesture, "proximity",
            G_CALLBACK((+[](GtkGestureStylus* stylus, gdouble x, gdouble y, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                auto* ctrl = GTK_EVENT_CONTROLLER(stylus);
                self->maybeLogCurrentEvent(ctrl);
                self->lastPointerPos = {x, y};

                GdkEvent* gdkEv = gtk_event_controller_get_current_event(ctrl);
                GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl);
                if (!dev && gdkEv) {
                    dev = gdk_event_get_device(gdkEv);
                }
                if (!dev) {
                    return;
                }
                GdkDeviceTool* tool = gtk_gesture_stylus_get_device_tool(stylus);
                if (!tool && gdkEv) {
                    tool = gdk_event_get_device_tool(gdkEv);
                }

                self->recordKnownDevice(dev);

                const GdkEventType gdkType = gdkEv ? gdk_event_get_event_type(gdkEv) : GDK_MOTION_NOTIFY;
                InputEvent ev = self->makeInputEvent(ctrl, MOTION_EVENT, x, y, dev, tool, 0, Point::NO_PRESSURE);
                if (ev.deviceClass == INPUT_DEVICE_IGNORE) {
                    return;
                }

                if (gdkType == GDK_PROXIMITY_OUT) {
                    ev.type = PROXIMITY_OUT_EVENT;
                    self->dispatchStylusEvent(ev);
                    ev.type = LEAVE_EVENT;
                    self->dispatchStylusEvent(ev);
                    return;
                }

                // Palm rejection on proximity/hover
                self->handRecognition->event(ev.deviceClass);
                if (self->isBlocked(TOUCHSCREEN)) {
                    self->cancelActiveTouchGestures();
                }

                if (gdkType == GDK_PROXIMITY_IN) {
                    ev.type = PROXIMITY_IN_EVENT;
                    self->dispatchStylusEvent(ev);
                    ev.type = ENTER_EVENT;
                    self->dispatchStylusEvent(ev);
                    return;
                }

                double xTilt = 0.0, yTilt = 0.0;
                if (gtk_gesture_stylus_get_axis(stylus, GDK_AXIS_XTILT, &xTilt)) {
                    ev.xTilt = xTilt;
                }
                if (gtk_gesture_stylus_get_axis(stylus, GDK_AXIS_YTILT, &yTilt)) {
                    ev.yTilt = yTilt;
                }
                self->dispatchStylusEvent(ev);
            })),
            this);

    // Stylus tip down / barrel button press
    g_signal_connect(
            this->stylusGesture, "down", G_CALLBACK((+[](GtkGestureStylus* stylus, gdouble x, gdouble y, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                auto* ctrl = GTK_EVENT_CONTROLLER(stylus);
                self->maybeLogCurrentEvent(ctrl);
                self->lastPointerPos = {x, y};

                GdkEvent* gdkEv = gtk_event_controller_get_current_event(ctrl);
                GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl);
                if (!dev && gdkEv) {
                    dev = gdk_event_get_device(gdkEv);
                }
                if (!dev) {
                    return;
                }
                GdkDeviceTool* tool = gtk_gesture_stylus_get_device_tool(stylus);
                if (!tool && gdkEv) {
                    tool = gdk_event_get_device_tool(gdkEv);
                }

                self->recordKnownDevice(dev);

                guint button = 1;
                if (gdkEv && gdk_event_get_event_type(gdkEv) == GDK_BUTTON_PRESS) {
                    button = gdk_button_event_get_button(gdkEv);
                } else if (guint curBtn = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(stylus));
                           curBtn != 0) {
                    button = curBtn;
                }

                double pressure = Point::NO_PRESSURE;
                if (!gtk_gesture_stylus_get_axis(stylus, GDK_AXIS_PRESSURE, &pressure)) {
                    pressure = Point::NO_PRESSURE;
                }

                InputEvent ev = self->makeInputEvent(ctrl, BUTTON_PRESS_EVENT, x, y, dev, tool, button, pressure);
                double xTilt = 0.0, yTilt = 0.0;
                if (gtk_gesture_stylus_get_axis(stylus, GDK_AXIS_XTILT, &xTilt)) {
                    ev.xTilt = xTilt;
                }
                if (gtk_gesture_stylus_get_axis(stylus, GDK_AXIS_YTILT, &yTilt)) {
                    ev.yTilt = yTilt;
                }

                if (ev.deviceClass == INPUT_DEVICE_IGNORE) {
                    gtk_gesture_set_state(GTK_GESTURE(stylus), GTK_EVENT_SEQUENCE_DENIED);
                    return;
                }

                // Palm rejection: notify HandRecognition and cancel any active touch gestures
                self->handRecognition->event(ev.deviceClass);
                if (ev.deviceClass == INPUT_DEVICE_PEN || ev.deviceClass == INPUT_DEVICE_ERASER) {
                    self->cancelActiveTouchGestures();
                }

                gtk_gesture_set_state(GTK_GESTURE(stylus), GTK_EVENT_SEQUENCE_CLAIMED);
                self->stylusDown = true;
                self->activeStylusButton = button;
                self->lastStylusState = ev.state;

                self->dispatchStylusEvent(ev);

                // Detect stylus double/triple tap on button 1 using GtkSettings double-click thresholds
                if (button == 1) {
                    int dblTime = 400;
                    int dblDist = 5;
                    if (GtkSettings* gtkSettings = gtk_widget_get_settings(self->widget)) {
                        g_object_get(gtkSettings, "gtk-double-click-time", &dblTime, "gtk-double-click-distance",
                                     &dblDist, nullptr);
                    }
                    const guint32 dt = ev.timestamp - self->lastStylusTapTime;
                    const double dist = self->lastStylusTapPos.distance(ev.absolute);
                    if (self->stylusTapCount > 0 && dt <= static_cast<guint32>(dblTime) && dist <= dblDist) {
                        self->stylusTapCount = std::min(self->stylusTapCount + 1, 3);
                    } else {
                        self->stylusTapCount = 1;
                    }
                    self->lastStylusTapTime = ev.timestamp;
                    self->lastStylusTapPos = ev.absolute;

                    if (self->stylusTapCount == 2) {
                        InputEvent tapEv = ev;
                        tapEv.type = BUTTON_2_PRESS_EVENT;
                        self->dispatchStylusEvent(tapEv);
                    } else if (self->stylusTapCount == 3) {
                        InputEvent tapEv = ev;
                        tapEv.type = BUTTON_3_PRESS_EVENT;
                        self->dispatchStylusEvent(tapEv);
                    }
                }
            })),
            this);

    // Stylus motion while touching: unfold high-frequency backlog BEFORE the current point!
    g_signal_connect(
            this->stylusGesture, "motion",
            G_CALLBACK((+[](GtkGestureStylus* stylus, gdouble x, gdouble y, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                auto* ctrl = GTK_EVENT_CONTROLLER(stylus);
                self->maybeLogCurrentEvent(ctrl);
                self->lastPointerPos = {x, y};

                GdkEvent* gdkEv = gtk_event_controller_get_current_event(ctrl);
                GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl);
                if (!dev && gdkEv) {
                    dev = gdk_event_get_device(gdkEv);
                }
                if (!dev) {
                    return;
                }
                GdkDeviceTool* tool = gtk_gesture_stylus_get_device_tool(stylus);
                if (!tool && gdkEv) {
                    tool = gdk_event_get_device_tool(gdkEv);
                }

                const auto scrollOffset = self->getScrollOffset();
                InputEvent baseEv = self->makeInputEvent(ctrl, MOTION_EVENT, x, y, dev, tool, 0, Point::NO_PRESSURE);
                if (baseEv.deviceClass == INPUT_DEVICE_IGNORE) {
                    return;
                }

                self->handRecognition->event(baseEv.deviceClass);
                if (self->isBlocked(TOUCHSCREEN)) {
                    self->cancelActiveTouchGestures();
                }

                // Synthesize mid-stroke barrel button changes if modifier button masks changed
                const auto checkBarrelMask = [&](GdkModifierType mask, guint btn) {
                    const bool wasDown = (self->lastStylusState & mask) != 0;
                    const bool isDown = (baseEv.state & mask) != 0;
                    if (wasDown != isDown) {
                        InputEvent btnEv = baseEv;
                        btnEv.type = isDown ? BUTTON_PRESS_EVENT : BUTTON_RELEASE_EVENT;
                        btnEv.button = btn;
                        self->dispatchStylusEvent(btnEv);
                    }
                };
                checkBarrelMask(GDK_BUTTON2_MASK, 2);
                checkBarrelMask(GDK_BUTTON3_MASK, 3);
                self->lastStylusState = baseEv.state;

                // High-frequency handwriting smoothness: unfold GTK4 stylus motion backlog
                GdkTimeCoord* backlog = nullptr;
                guint nElems = 0;
                if (gtk_gesture_stylus_get_backlog(stylus, &backlog, &nElems) && backlog != nullptr) {
                    for (guint i = 0; i < nElems; ++i) {
                        const GdkTimeCoord& coord = backlog[i];
                        if ((coord.flags & (GDK_AXIS_FLAG_X | GDK_AXIS_FLAG_Y)) !=
                            (GDK_AXIS_FLAG_X | GDK_AXIS_FLAG_Y)) {
                            continue;
                        }
                        InputEvent histEv = baseEv;
                        histEv.type = MOTION_EVENT;
                        histEv.timestamp = coord.time;
                        histEv.absolute = {coord.axes[GDK_AXIS_X], coord.axes[GDK_AXIS_Y]};
                        histEv.relative = histEv.absolute + scrollOffset;
                        histEv.pressure = (coord.flags & GDK_AXIS_FLAG_PRESSURE) ? coord.axes[GDK_AXIS_PRESSURE] :
                                                                                   Point::NO_PRESSURE;
                        histEv.xTilt = (coord.flags & GDK_AXIS_FLAG_XTILT) ? coord.axes[GDK_AXIS_XTILT] : 0.0;
                        histEv.yTilt = (coord.flags & GDK_AXIS_FLAG_YTILT) ? coord.axes[GDK_AXIS_YTILT] : 0.0;
                        self->dispatchStylusEvent(histEv);
                    }
                    g_free(backlog);
                }

                // Feed the current (most recent) stylus point
                double pressure = Point::NO_PRESSURE;
                if (gtk_gesture_stylus_get_axis(stylus, GDK_AXIS_PRESSURE, &pressure)) {
                    baseEv.pressure = pressure;
                }
                double xTilt = 0.0, yTilt = 0.0;
                if (gtk_gesture_stylus_get_axis(stylus, GDK_AXIS_XTILT, &xTilt)) {
                    baseEv.xTilt = xTilt;
                }
                if (gtk_gesture_stylus_get_axis(stylus, GDK_AXIS_YTILT, &yTilt)) {
                    baseEv.yTilt = yTilt;
                }
                self->dispatchStylusEvent(baseEv);
            })),
            this);

    // Stylus lift / barrel button release
    g_signal_connect(
            this->stylusGesture, "up", G_CALLBACK((+[](GtkGestureStylus* stylus, gdouble x, gdouble y, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                auto* ctrl = GTK_EVENT_CONTROLLER(stylus);
                self->maybeLogCurrentEvent(ctrl);
                self->lastPointerPos = {x, y};

                GdkEvent* gdkEv = gtk_event_controller_get_current_event(ctrl);
                GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl);
                if (!dev && gdkEv) {
                    dev = gdk_event_get_device(gdkEv);
                }
                GdkDeviceTool* tool = gtk_gesture_stylus_get_device_tool(stylus);
                if (!tool && gdkEv) {
                    tool = gdk_event_get_device_tool(gdkEv);
                }

                guint button = self->activeStylusButton ? self->activeStylusButton : 1;
                if (gdkEv && gdk_event_get_event_type(gdkEv) == GDK_BUTTON_RELEASE) {
                    button = gdk_button_event_get_button(gdkEv);
                }

                self->stylusDown = false;
                self->activeStylusButton = 0;

                if (dev) {
                    InputEvent ev = self->makeInputEvent(ctrl, BUTTON_RELEASE_EVENT, x, y, dev, tool, button,
                                                         Point::NO_PRESSURE);
                    self->dispatchStylusEvent(ev);
                }
            })),
            this);

    g_signal_connect(
            this->stylusGesture, "cancel", G_CALLBACK((+[](GtkGesture* gesture, GdkEventSequence*, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                if (!self->stylusDown) {
                    return;
                }
                auto* ctrl = GTK_EVENT_CONTROLLER(gesture);
                GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl);
                GdkDeviceTool* tool = gtk_gesture_stylus_get_device_tool(GTK_GESTURE_STYLUS(gesture));
                self->stylusDown = false;
                self->activeStylusButton = 0;
                if (dev) {
                    InputEvent ev = self->makeInputEvent(ctrl, GRAB_BROKEN_EVENT, self->lastPointerPos.x,
                                                         self->lastPointerPos.y, dev, tool, 0, Point::NO_PRESSURE);
                    self->dispatchStylusEvent(ev);
                }
            })),
            this);

    addController(GTK_EVENT_CONTROLLER(this->stylusGesture));
}

void InputContext::setupMouseControllers() {
    // 1. GtkGestureClick (button = 0) for press/release and native n_press (double/triple click)
    this->mouseClickGesture = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(this->mouseClickGesture), 0);

    // 2. GtkGestureDrag (button = 0) grouped with click for drag motion (including outside widget bounds)
    this->mouseDragGesture = gtk_gesture_drag_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(this->mouseDragGesture), 0);
    gtk_gesture_group(this->mouseClickGesture, this->mouseDragGesture);

    g_signal_connect(
            this->mouseClickGesture, "pressed",
            G_CALLBACK((+[](GtkGestureClick* click, gint nPress, gdouble x, gdouble y, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                auto* ctrl = GTK_EVENT_CONTROLLER(click);
                if (isStylusEvent(ctrl) || isTouchEvent(ctrl)) {
                    gtk_gesture_set_state(GTK_GESTURE(click), GTK_EVENT_SEQUENCE_DENIED);
                    return;
                }
                self->maybeLogCurrentEvent(ctrl);
                self->lastPointerPos = {x, y};

                GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl);
                if (!dev) {
                    return;
                }
                self->recordKnownDevice(dev);

                const guint button = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(click));
                InputEvent ev = self->makeInputEvent(ctrl, BUTTON_PRESS_EVENT, x, y, dev, nullptr, button,
                                                     Point::NO_PRESSURE);
                if (ev.deviceClass == INPUT_DEVICE_IGNORE) {
                    gtk_gesture_set_state(GTK_GESTURE(click), GTK_EVENT_SEQUENCE_DENIED);
                    return;
                }

                self->activeMouseButton = button;
                self->dispatchMouseEvent(ev);

                if (nPress == 2) {
                    InputEvent dblEv = ev;
                    dblEv.type = BUTTON_2_PRESS_EVENT;
                    self->dispatchMouseEvent(dblEv);
                } else if (nPress == 3) {
                    InputEvent triEv = ev;
                    triEv.type = BUTTON_3_PRESS_EVENT;
                    self->dispatchMouseEvent(triEv);
                }
            })),
            this);

    g_signal_connect(
            this->mouseClickGesture, "released",
            G_CALLBACK((+[](GtkGestureClick* click, gint /*nPress*/, gdouble x, gdouble y, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                auto* ctrl = GTK_EVENT_CONTROLLER(click);
                if (isStylusEvent(ctrl) || isTouchEvent(ctrl)) {
                    return;
                }
                self->maybeLogCurrentEvent(ctrl);
                self->lastPointerPos = {x, y};

                if (self->activeMouseButton == 0) {
                    return;
                }
                const guint button = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(click));
                const guint releaseButton = button ? button : self->activeMouseButton;
                self->activeMouseButton = 0;

                if (GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl)) {
                    InputEvent ev = self->makeInputEvent(ctrl, BUTTON_RELEASE_EVENT, x, y, dev, nullptr, releaseButton,
                                                         Point::NO_PRESSURE);
                    self->dispatchMouseEvent(ev);
                }
            })),
            this);

    g_signal_connect(
            this->mouseClickGesture, "unpaired-release",
            G_CALLBACK((+[](GtkGestureClick* click, gdouble x, gdouble y, guint button, GdkEventSequence*, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                auto* ctrl = GTK_EVENT_CONTROLLER(click);
                if (isStylusEvent(ctrl) || isTouchEvent(ctrl)) {
                    return;
                }
                if (self->activeMouseButton != 0 && self->activeMouseButton == button) {
                    self->activeMouseButton = 0;
                    if (GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl)) {
                        InputEvent ev = self->makeInputEvent(ctrl, BUTTON_RELEASE_EVENT, x, y, dev, nullptr, button,
                                                             Point::NO_PRESSURE);
                        self->dispatchMouseEvent(ev);
                    }
                }
            })),
            this);

    g_signal_connect(
            this->mouseClickGesture, "cancel", G_CALLBACK((+[](GtkGesture* gesture, GdkEventSequence*, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                if (self->activeMouseButton == 0) {
                    return;
                }
                self->activeMouseButton = 0;
                self->mouseDragging = false;
                auto* ctrl = GTK_EVENT_CONTROLLER(gesture);
                if (GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl)) {
                    InputEvent ev = self->makeInputEvent(ctrl, GRAB_BROKEN_EVENT, self->lastPointerPos.x,
                                                         self->lastPointerPos.y, dev, nullptr, 0, Point::NO_PRESSURE);
                    self->dispatchMouseEvent(ev);
                }
            })),
            this);

    g_signal_connect(
            this->mouseDragGesture, "drag-begin",
            G_CALLBACK((+[](GtkGestureDrag* drag, gdouble startX, gdouble startY, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                auto* ctrl = GTK_EVENT_CONTROLLER(drag);
                if (isStylusEvent(ctrl) || isTouchEvent(ctrl)) {
                    gtk_gesture_set_state(GTK_GESTURE(drag), GTK_EVENT_SEQUENCE_DENIED);
                    return;
                }
                self->mouseDragStart = {startX, startY};
                self->mouseDragging = true;
            })),
            this);

    g_signal_connect(
            this->mouseDragGesture, "drag-update",
            G_CALLBACK((+[](GtkGestureDrag* drag, gdouble offsetX, gdouble offsetY, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                auto* ctrl = GTK_EVENT_CONTROLLER(drag);
                if (isStylusEvent(ctrl) || isTouchEvent(ctrl)) {
                    return;
                }
                self->maybeLogCurrentEvent(ctrl);
                const double x = self->mouseDragStart.x + offsetX;
                const double y = self->mouseDragStart.y + offsetY;
                self->lastPointerPos = {x, y};

                if (GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl)) {
                    InputEvent ev = self->makeInputEvent(ctrl, MOTION_EVENT, x, y, dev, nullptr, 0, Point::NO_PRESSURE);
                    self->dispatchMouseEvent(ev);
                }
            })),
            this);

    g_signal_connect(
            this->mouseDragGesture, "drag-end",
            G_CALLBACK((+[](GtkGestureDrag* drag, gdouble offsetX, gdouble offsetY, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                auto* ctrl = GTK_EVENT_CONTROLLER(drag);
                self->mouseDragging = false;
                if (isStylusEvent(ctrl) || isTouchEvent(ctrl)) {
                    return;
                }
                // Ensure release is delivered once even if mouseClick did not emit released
                if (self->activeMouseButton != 0) {
                    const guint releaseButton = self->activeMouseButton;
                    self->activeMouseButton = 0;
                    const double x = self->mouseDragStart.x + offsetX;
                    const double y = self->mouseDragStart.y + offsetY;
                    self->lastPointerPos = {x, y};
                    if (GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl)) {
                        InputEvent ev = self->makeInputEvent(ctrl, BUTTON_RELEASE_EVENT, x, y, dev, nullptr,
                                                             releaseButton, Point::NO_PRESSURE);
                        self->dispatchMouseEvent(ev);
                    }
                }
            })),
            this);

    // 3. GtkEventControllerMotion for hover (enter, motion, leave)
    GtkEventController* motionCtrl = gtk_event_controller_motion_new();

    g_signal_connect(
            motionCtrl, "enter", G_CALLBACK((+[](GtkEventControllerMotion* motion, gdouble x, gdouble y, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                auto* ctrl = GTK_EVENT_CONTROLLER(motion);
                self->lastPointerPos = {x, y};
                if (isStylusEvent(ctrl) || isTouchEvent(ctrl)) {
                    return;
                }
                self->maybeLogCurrentEvent(ctrl);
                if (GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl)) {
                    self->recordKnownDevice(dev);
                    InputEvent ev = self->makeInputEvent(ctrl, ENTER_EVENT, x, y, dev, nullptr, 0, Point::NO_PRESSURE);
                    self->dispatchMouseEvent(ev);
                }
            })),
            this);

    g_signal_connect(
            motionCtrl, "motion", G_CALLBACK((+[](GtkEventControllerMotion* motion, gdouble x, gdouble y, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                auto* ctrl = GTK_EVENT_CONTROLLER(motion);
                self->lastPointerPos = {x, y};
                if (isStylusEvent(ctrl) || isTouchEvent(ctrl) || self->mouseDragging) {
                    return;
                }
                self->maybeLogCurrentEvent(ctrl);
                if (GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl)) {
                    InputEvent ev = self->makeInputEvent(ctrl, MOTION_EVENT, x, y, dev, nullptr, 0, Point::NO_PRESSURE);
                    self->dispatchMouseEvent(ev);
                }
            })),
            this);

    g_signal_connect(
            motionCtrl, "leave", G_CALLBACK((+[](GtkEventControllerMotion* motion, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                auto* ctrl = GTK_EVENT_CONTROLLER(motion);
                if (isStylusEvent(ctrl) || isTouchEvent(ctrl)) {
                    return;
                }
                self->maybeLogCurrentEvent(ctrl);
                if (GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl)) {
                    InputEvent ev = self->makeInputEvent(ctrl, LEAVE_EVENT, self->lastPointerPos.x,
                                                         self->lastPointerPos.y, dev, nullptr, 0, Point::NO_PRESSURE);
                    self->dispatchMouseEvent(ev);
                }
            })),
            this);

    addController(GTK_EVENT_CONTROLLER(this->mouseClickGesture));
    addController(GTK_EVENT_CONTROLLER(this->mouseDragGesture));
    addController(motionCtrl);
}

void InputContext::setupTouchControllers() {
    // Pinch-to-zoom + 2-finger pan (GtkGestureZoom) grouped with 1-finger touch drag/drawing (GtkGestureDrag)
    this->touchZoomGesture = gtk_gesture_zoom_new();
    this->touchDragGesture = gtk_gesture_drag_new();
    gtk_gesture_single_set_touch_only(GTK_GESTURE_SINGLE(this->touchDragGesture), true);
    gtk_gesture_group(this->touchZoomGesture, this->touchDragGesture);

    g_signal_connect(
            this->touchDragGesture, "drag-begin",
            G_CALLBACK((+[](GtkGestureDrag* drag, gdouble startX, gdouble startY, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                auto* ctrl = GTK_EVENT_CONTROLLER(drag);
                if (self->isBlocked(TOUCHSCREEN) || isTouchpadEvent(ctrl) || isStylusEvent(ctrl)) {
                    gtk_gesture_set_state(GTK_GESTURE(drag), GTK_EVENT_SEQUENCE_DENIED);
                    return;
                }
                self->maybeLogCurrentEvent(ctrl);
                GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl);
                if (!dev) {
                    return;
                }
                self->recordKnownDevice(dev);

                GdkEventSequence* seq = gtk_gesture_single_get_current_sequence(GTK_GESTURE_SINGLE(drag));
                InputEvent ev = self->makeInputEvent(ctrl, BUTTON_PRESS_EVENT, startX, startY, dev, nullptr, 1,
                                                     Point::NO_PRESSURE, seq);
                if (ev.deviceClass != INPUT_DEVICE_TOUCHSCREEN) {
                    if (ev.deviceClass == INPUT_DEVICE_IGNORE) {
                        gtk_gesture_set_state(GTK_GESTURE(drag), GTK_EVENT_SEQUENCE_DENIED);
                    }
                    return;
                }

                self->touchDragStart = {startX, startY};
                if (!self->view) {
                    // DeviceTestingArea handles sequences in touchZoom begin/update/end
                    return;
                }

                if (self->getSettings()->getTouchDrawingEnabled() && self->touchDrawingHandler) {
                    self->touchDrawingHandler->handle(ev);
                }
                self->touchHandler->onPanBegin({startX, startY});
            })),
            this);

    g_signal_connect(
            this->touchDragGesture, "drag-update",
            G_CALLBACK((+[](GtkGestureDrag* drag, gdouble offsetX, gdouble offsetY, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                auto* ctrl = GTK_EVENT_CONTROLLER(drag);
                if (!self->view || self->isBlocked(TOUCHSCREEN) || self->touchHandler->isZooming()) {
                    return;
                }
                self->maybeLogCurrentEvent(ctrl);
                const double x = self->touchDragStart.x + offsetX;
                const double y = self->touchDragStart.y + offsetY;

                if (self->getSettings()->getTouchDrawingEnabled() && self->touchDrawingHandler) {
                    GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl);
                    GdkEventSequence* seq = gtk_gesture_single_get_current_sequence(GTK_GESTURE_SINGLE(drag));
                    InputEvent ev = self->makeInputEvent(ctrl, MOTION_EVENT, x, y, dev, nullptr, 0, Point::NO_PRESSURE,
                                                         seq);
                    if (self->touchDrawingHandler->handle(ev)) {
                        return;
                    }
                }
                self->touchHandler->onPanUpdate({x, y});
            })),
            this);

    g_signal_connect(
            this->touchDragGesture, "drag-end",
            G_CALLBACK((+[](GtkGestureDrag* drag, gdouble offsetX, gdouble offsetY, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                auto* ctrl = GTK_EVENT_CONTROLLER(drag);
                if (!self->view) {
                    return;
                }
                self->maybeLogCurrentEvent(ctrl);
                const double x = self->touchDragStart.x + offsetX;
                const double y = self->touchDragStart.y + offsetY;
                if (self->getSettings()->getTouchDrawingEnabled() && self->touchDrawingHandler) {
                    GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl);
                    GdkEventSequence* seq = gtk_gesture_single_get_current_sequence(GTK_GESTURE_SINGLE(drag));
                    InputEvent ev = self->makeInputEvent(ctrl, BUTTON_RELEASE_EVENT, x, y, dev, nullptr, 1,
                                                         Point::NO_PRESSURE, seq);
                    self->touchDrawingHandler->handle(ev);
                }
                self->touchHandler->onPanEnd();
            })),
            this);

    g_signal_connect(
            this->touchDragGesture, "cancel", G_CALLBACK((+[](GtkGesture* gesture, GdkEventSequence* seq, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                if (!self->view) {
                    return;
                }
                auto* ctrl = GTK_EVENT_CONTROLLER(gesture);
                if (self->touchDrawingHandler) {
                    GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl);
                    InputEvent ev = self->makeInputEvent(ctrl, GRAB_BROKEN_EVENT, self->touchDragStart.x,
                                                         self->touchDragStart.y, dev, nullptr, 1, Point::NO_PRESSURE,
                                                         seq);
                    self->touchDrawingHandler->cancelActiveStroke(ev);
                }
                self->touchHandler->onPanEnd();
            })),
            this);

    // GtkGestureZoom: handles 2-finger pinch-to-zoom + 2-finger pan (and touch sequence forwarding for DeviceTestingArea)
    g_signal_connect(
            this->touchZoomGesture, "begin", G_CALLBACK((+[](GtkGesture* gesture, GdkEventSequence* seq, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                auto* ctrl = GTK_EVENT_CONTROLLER(gesture);
                // Deny touchpad pinch here: ZoomControl handles touchpad pinch with TouchpadZoomGuard
                if (self->isBlocked(TOUCHSCREEN) || isTouchpadEvent(ctrl) || !isTouchEvent(ctrl)) {
                    gtk_gesture_set_state(gesture, GTK_EVENT_SEQUENCE_DENIED);
                    return;
                }
                self->maybeLogCurrentEvent(ctrl);
                GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl);
                if (!dev) {
                    return;
                }
                self->recordKnownDevice(dev);

                double px = 0.0, py = 0.0;
                gtk_gesture_get_point(gesture, seq, &px, &py);
                InputEvent ev = self->makeInputEvent(ctrl, BUTTON_PRESS_EVENT, px, py, dev, nullptr, 1,
                                                     Point::NO_PRESSURE, seq);
                if (ev.deviceClass != INPUT_DEVICE_TOUCHSCREEN) {
                    gtk_gesture_set_state(gesture, GTK_EVENT_SEQUENCE_DENIED);
                    return;
                }

                if (!self->view) {
                    // DeviceTestingArea testing mode
                    self->touchHandler->handle(ev);
                    return;
                }

                if (gtk_gesture_is_active(gesture)) {
                    // 2nd finger landed: transition cleanly from 1-finger drawing/pan to 2-finger pinch/pan
                    gtk_gesture_set_state(gesture, GTK_EVENT_SEQUENCE_CLAIMED);
                    if (self->touchDrawingHandler) {
                        self->touchDrawingHandler->cancelActiveStroke(ev);
                    }
                    double cx = 0.0, cy = 0.0;
                    if (gtk_gesture_get_bounding_box_center(gesture, &cx, &cy)) {
                        self->touchHandler->onZoomBegin({cx, cy});
                    }
                }
            })),
            this);

    g_signal_connect(
            this->touchZoomGesture, "update", G_CALLBACK((+[](GtkGesture* gesture, GdkEventSequence* seq, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                if (self->view) {
                    return;
                }
                // DeviceTestingArea testing mode
                auto* ctrl = GTK_EVENT_CONTROLLER(gesture);
                self->maybeLogCurrentEvent(ctrl);
                double px = 0.0, py = 0.0;
                gtk_gesture_get_point(gesture, seq, &px, &py);
                if (GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl)) {
                    InputEvent ev = self->makeInputEvent(ctrl, MOTION_EVENT, px, py, dev, nullptr, 0,
                                                         Point::NO_PRESSURE, seq);
                    self->touchHandler->handle(ev);
                }
            })),
            this);

    g_signal_connect(
            this->touchZoomGesture, "scale-changed", G_CALLBACK((+[](GtkGestureZoom* zoom, gdouble scale, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                if (!self->view) {
                    return;
                }
                auto* ctrl = GTK_EVENT_CONTROLLER(zoom);
                if (self->isBlocked(TOUCHSCREEN)) {
                    self->touchHandler->onZoomEnd();
                    return;
                }
                self->maybeLogCurrentEvent(ctrl);
                double cx = 0.0, cy = 0.0;
                if (gtk_gesture_get_bounding_box_center(GTK_GESTURE(zoom), &cx, &cy)) {
                    self->touchHandler->onZoomUpdate(scale, {cx, cy});
                }
            })),
            this);

    g_signal_connect(
            this->touchZoomGesture, "end", G_CALLBACK((+[](GtkGesture* gesture, GdkEventSequence* seq, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                auto* ctrl = GTK_EVENT_CONTROLLER(gesture);
                if (!self->view) {
                    double px = 0.0, py = 0.0;
                    gtk_gesture_get_point(gesture, seq, &px, &py);
                    if (GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl)) {
                        InputEvent ev = self->makeInputEvent(ctrl, BUTTON_RELEASE_EVENT, px, py, dev, nullptr, 1,
                                                             Point::NO_PRESSURE, seq);
                        self->touchHandler->handle(ev);
                    }
                    return;
                }
                if (!gtk_gesture_is_active(gesture)) {
                    self->touchHandler->onZoomEnd();
                }
            })),
            this);

    g_signal_connect(
            this->touchZoomGesture, "cancel", G_CALLBACK((+[](GtkGesture* gesture, GdkEventSequence* seq, gpointer d) {
                auto* self = static_cast<InputContext*>(d);
                auto* ctrl = GTK_EVENT_CONTROLLER(gesture);
                if (!self->view) {
                    double px = 0.0, py = 0.0;
                    gtk_gesture_get_point(gesture, seq, &px, &py);
                    if (GdkDevice* dev = gtk_event_controller_get_current_event_device(ctrl)) {
                        InputEvent ev = self->makeInputEvent(ctrl, BUTTON_RELEASE_EVENT, px, py, dev, nullptr, 1,
                                                             Point::NO_PRESSURE, seq);
                        self->touchHandler->handle(ev);
                    }
                    return;
                }
                self->touchHandler->onZoomCancel();
            })),
            this);

    addController(GTK_EVENT_CONTROLLER(this->touchZoomGesture));
    addController(GTK_EVENT_CONTROLLER(this->touchDragGesture));
}

void InputContext::setupScrollController() {
    GtkEventController* scrollCtrl = gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES);
    g_signal_connect(
            scrollCtrl, "scroll",
            G_CALLBACK((+[](GtkEventControllerScroll* scroll, gdouble /*dx*/, gdouble dy, gpointer d) -> gboolean {
                auto* self = static_cast<InputContext*>(d);
                auto* ctrl = GTK_EVENT_CONTROLLER(scroll);
                self->maybeLogCurrentEvent(ctrl);

                if (!self->view) {
                    return GDK_EVENT_PROPAGATE;
                }

                const auto state =
                        gtk_event_controller_get_current_event_state(ctrl) & gtk_accelerator_get_default_mod_mask();
                if ((state & GDK_CONTROL_MASK) && !(state & ~(GDK_CONTROL_MASK | GDK_SHIFT_MASK))) {
                    if (dy != 0.0) {
                        const ZoomDirection dir = dy < 0.0 ? ZOOM_IN : ZOOM_OUT;
                        self->view->getControl()->getZoomControl()->zoomScroll(dir, self->lastPointerPos);
                    }
                    return GDK_EVENT_STOP;
                }

                // Hand normal wheel/touchpad scroll to GtkScrolledWindow
                return GDK_EVENT_PROPAGATE;
            })),
            this);
    addController(scrollCtrl);
}

auto InputContext::getXournal() const -> GtkXournal* { return GTK_XOURNAL(widget); }

auto InputContext::getView() const -> XournalView* { return view; }

auto InputContext::getSettings() const -> Settings* { return settings; }

auto InputContext::getToolHandler() const -> ToolHandler* { return view->getControl()->getToolHandler(); }

auto InputContext::getScrollHandling() const -> ScrollHandling* { return this->scrollHandling; }

auto InputContext::getHandRecognition() const -> HandRecognition* { return this->handRecognition.get(); }

auto InputContext::getLastPointerPosition() const -> xoj::util::Point<double> { return this->lastPointerPos; }

void InputContext::setGeometryToolInputHandler(std::unique_ptr<GeometryToolInputHandler> handler) {
    this->geometryToolInputHandler = std::move(handler);
}

auto InputContext::getGeometryToolInputHandler() const -> GeometryToolInputHandler* {
    return geometryToolInputHandler.get();
}

void InputContext::resetGeometryToolInputHandler() {
    this->geomStylusActive = false;
    this->geomMouseActive = false;
    this->geomTouchActive = false;
    this->geometryToolInputHandler.reset();
}

/**
 * Focus the widget
 */
void InputContext::focusWidget() {
    if (!gtk_widget_has_focus(widget)) {
        gtk_widget_grab_focus(widget);
    }
}

void InputContext::blockDevice(InputContext::DeviceType deviceType) {
    if (geometryToolInputHandler) {
        geometryToolInputHandler->blockDevice(deviceType);
    }
    switch (deviceType) {
        case MOUSE:
            this->mouseHandler->block(true);
            break;
        case STYLUS:
            this->stylusHandler->block(true);
            break;
        case TOUCHSCREEN:
            this->cancelActiveTouchGestures();
            if (this->touchDrawingHandler) {
                this->touchDrawingHandler->block(true);
            }
            this->touchHandler->block(true);
            break;
    }
}

void InputContext::unblockDevice(InputContext::DeviceType deviceType) {
    if (geometryToolInputHandler) {
        geometryToolInputHandler->unblockDevice(deviceType);
    }
    switch (deviceType) {
        case MOUSE:
            this->mouseHandler->block(false);
            break;
        case STYLUS:
            this->stylusHandler->block(false);
            break;
        case TOUCHSCREEN:
            if (this->touchDrawingHandler) {
                this->touchDrawingHandler->block(false);
            }
            this->touchHandler->block(false);
            break;
    }
}

auto InputContext::isBlocked(InputContext::DeviceType deviceType) -> bool {
    switch (deviceType) {
        case MOUSE:
            return this->mouseHandler->isBlocked();
        case STYLUS:
            return this->stylusHandler->isBlocked();
        case TOUCHSCREEN:
            return this->touchHandler->isBlocked() ||
                   (this->touchDrawingHandler && this->touchDrawingHandler->isBlocked());
    }
    return false;
}

void InputContext::printDebug(GdkEvent* event) {
#ifdef DEBUG_INPUT
    if (!event) {
        return;
    }
    auto print = [&]() {
        GdkDevice* device = gdk_event_get_device(event);
        if (device) {
            static constexpr const char* inputClassToString[] = {"INPUT_DEVICE_MOUSE", "INPUT_DEVICE_PEN",
                                                                 "INPUT_DEVICE_ERASER", "INPUT_DEVICE_TOUCHSCREEN",
                                                                 "INPUT_DEVICE_IGNORE"};
            InputDeviceClass deviceClass =
                    InputEvents::translateDeviceType(device, gdk_event_get_device_tool(event), this->getSettings());
            std::cout << "Device Class:\t" << inputClassToString[deviceClass] << "\treceived:\n";
        } else {
            std::cout << "Device Class:\t: none (device is NULL)\n";
        }
        xoj::input::printGdkEvent(std::cout, event, 0);
    };

#ifndef DEBUG_INPUT_PRINT_ALL_MOTION_EVENTS
    static bool motionEventBlock = false;
    if (gdk_event_get_event_type(event) == GDK_MOTION_NOTIFY) {
        if (!motionEventBlock) {
            motionEventBlock = true;
            print();
        }
    } else {
        motionEventBlock = false;
        print();
    }
#else
    print();
#endif  // DEBUG_INPUT_PRINT_ALL_MOTION_EVENTS
#else
    (void)event;
#endif  // DEBUG_INPUT
}
