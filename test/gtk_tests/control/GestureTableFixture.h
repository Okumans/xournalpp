/*
 * Xournal++
 *
 * For tables of gestures: the events of the devices as the canvas gets them, and what there is after them in one line
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <cairo.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../PageViewTestPeer.h"
#include "control/PageBackgroundChangeController.h"
#include "control/ToolHandler.h"
#include "control/settings/ButtonConfig.h"
#include "gui/inputdevices/InputContext.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/widgets/XournalWidget.h"
#include "model/DocumentWrite.h"
#include "undo/UndoRedoHandler.h"
#include "util/raii/CairoWrappers.h"

#include "ToolFixture.h"

namespace xoj::test {

struct P {
    double x;
    double y;
};

class GestureTableFixture: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
    }
    void TearDown() override {
        if (control) {
            tearDown();
        }
    }

    /// A window with two empty pages, or with one: that is the current one in any case
    void open(ToolType type, double zoom, bool twoPages = true) {
        setUp();
        if (twoPages) {
            control->getPageBackgroundChangeController()->insertNewPage(1, false);
        }
        control->firePageSelected(page);
        control->getZoomControl()->setZoom(zoom);
        pump();
        // Scrolling at the edge goes by the clock: how far would depend on how fast the machine is
        control->getSettings()->setEdgePanSpeed(0);
        tool = type;
    }

    /// The three strokes
    virtual void addElements() {
        named[addStroke(100)] = "a";
        edit([&](const DocumentWrite& write) {
            page->addLayer(write, new Layer());
            page->setSelectedLayerId(write, 2);
        });
        named[addStroke(200)] = "b";
        named[addStroke(300)] = "c";
    }

    /// The elements, and everything else as at the start
    virtual void reset() {
        notes.clear();
        control->clearSelectionEndText();
        deviceClass = INPUT_DEVICE_MOUSE;
        state = GdkModifierType(0);
        finger = nullptr;
        control->getSettings()->setTouchDrawingEnabled(false);
        control->getSettings()->setInputSystemTPCButtonEnabled(false);
        control->firePageSelected(page);
        control->getUndoRedoHandler()->clearContents();
        std::vector<std::unique_ptr<Layer>> removed;
        edit([&](const DocumentWrite& write) {
            // The page puts an empty layer in when the last one goes: it is the one to go on with
            for (Layer* layer: std::vector<Layer*>(page->getLayers())) {
                page->removeLayer(write, layer);
                removed.emplace_back(layer);
            }
            page->setSelectedLayerId(write, 1);
        });
        ASSERT_EQ(page->getLayerCount(), 1U);
        named.clear();
        addElements();
        control->getUndoRedoHandler()->clearContents();
        choose(tool);
    }

    bool isBox() const {
        return tool == TOOL_SELECT_RECT || tool == TOOL_SELECT_MULTILAYER_RECT || tool == TOOL_SMART_SELECT;
    }

    void setButtons(bool buttonIsTip, bool buttonHasTheTool) {
        deviceClass = INPUT_DEVICE_PEN;
        control->getSettings()->setInputSystemTPCButtonEnabled(buttonIsTip);
        *control->getSettings()->getButtonConfig(BUTTON_STYLUS_ONE) =
                ButtonConfig(buttonHasTheTool ? tool : TOOL_NONE, std::nullopt, TOOL_SIZE_NONE,
                             DRAWING_TYPE_DONT_CHANGE, ERASER_TYPE_NONE);
        control->getToolHandler()->loadButtonSettings();
    }

    /// An event as the canvas gets it, at page coordinates
    void send(InputEventType type, P at, guint button = 0, GdkEventSequence* finger = nullptr) {
        auto* input = GTK_XOURNAL(xournal->getWidget())->input;
        const auto origin = view->getPixelPosition();
        const double zoom = xournal->getZoom();
        InputEvent e;
        e.type = type;
        auto* seat = gdk_display_get_default_seat(gtk_widget_get_display(xournal->getWidget()));
        const bool touch = deviceClass == INPUT_DEVICE_TOUCHSCREEN;
        e.device = touch ? gdk_seat_get_keyboard(seat) : gdk_seat_get_pointer(seat);
        e.deviceId = DeviceId(e.device);
        e.timestamp = time += 50;
        e.relative = {origin.x + at.x * zoom, origin.y + at.y * zoom};
        e.absolute = e.relative;
        e.button = button;
        e.state = state;
        e.deviceName = touch ? "test touch" : "test device";
        e.deviceClass = deviceClass;
        e.sequence = finger;
        if (deviceClass == INPUT_DEVICE_MOUSE) {
            input->dispatchMouseEventForTest(e);
        } else {
            input->dispatchStylusEventForTest(e);
        }
        pump();
    }
    void press(P at) { send(BUTTON_PRESS_EVENT, at, 1, finger); }
    void move(P at) { send(MOTION_EVENT, at, 0, finger); }
    void release(P at) { send(BUTTON_RELEASE_EVENT, at, 1, finger); }
    void click(P at) {
        press(at);
        release(at);
    }

    /// Everything of a drag around this area but the release; select object can only press in the middle
    void dragAround(P from, P to) {
        if (tool == TOOL_SELECT_OBJECT) {
            last = {(from.x + to.x) / 2, (from.y + to.y) / 2};
            press(last);
            move({last.x + 5, last.y});
            return;
        }
        press(from);
        move({to.x, from.y});
        move(to);
        last = to;
        if (!isBox()) {
            last = {from.x, to.y};
            move(last);
        }
    }
    void selectAround(P from, P to) {
        dragAround(from, to);
        release(last);
    }
    /// What the later parts of a drag do after something has come between
    void goOnAndRelease() {
        move({last.x + 20, last.y + 20});
        release({last.x + 20, last.y + 20});
    }

    void key(guint keyval) {
        KeyEvent event{};
        event.keyval = keyval;
        xournal->onKeyPressEvent(event);
        xournal->onKeyReleaseEvent(event);
        pump();
    }

    /// The names of the selected elements and their layer
    std::string selected() const {
        const EditSelection* selection = xournal->getSelection();
        if (!selection) {
            return "-";
        }
        std::string out;
        for (const Element* e: selection->getElementsView()) {
            const auto it = named.find(e);
            out += it == named.end() ? "?" : it->second;
        }
        return out + std::to_string(page->getSelectedLayerId());
    }

    /// What a case is about: what is selected
    virtual std::string outcome() const { return selected(); }

    /// Something to record in the middle of a case
    void note() { notes += PageViewTestPeer::gesture(view, control.get()) + "/" + outcome() + " "; }

    /// What there is when the case is over, and whether the pen draws one stroke then
    std::string finish() {
        std::string out = notes + outcome();
        if (const std::string gesture = PageViewTestPeer::gesture(view, control.get()); !gesture.empty()) {
            out += " still:" + gesture;
        }
        if (view->hasOverlayViews()) {
            out += " still drawn";
        }
        if (GTK_XOURNAL(xournal->getWidget())->input->hasActiveInput()) {
            out += " input runs";
        }
        if (control->getToolHandler()->getToolType() != tool) {
            out += " tool:" + std::string(toolTypeToString(control->getToolHandler()->getToolType()));
        }
        if (control->getUndoRedoHandler()->canUndo()) {
            out += " undo:" + control->getUndoRedoHandler()->undoDescription();
        }
        control->clearSelection();
        state = GdkModifierType(0);
        deviceClass = INPUT_DEVICE_MOUSE;
        finger = nullptr;
        edit([&](const DocumentWrite& write) { page->setLayerVisible(write, page->getSelectedLayerId(), true); });
        choose(TOOL_PEN);
        const size_t before = elementCount();
        press({100, 500});
        move({150, 520});
        move({200, 540});
        release({200, 540});
        if (elementCount() != before + 1) {
            out += " THE PEN DOES NOT DRAW";
        }
        return out;
    }

    /// The canvas over the page, as it is painted
    std::vector<uint32_t> picture(const std::function<void(cairo_t*)>& paintOver = {}) {
        const int w = view->getDisplayWidth();
        const int h = view->getDisplayHeight();
        xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h), xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
        GdkRectangle area{0, 0, w, h};
        view->paintPage(cr.get(), &area);
        if (paintOver) {
            paintOver(cr.get());
        }
        cairo_surface_flush(surface.get());
        const auto* data = reinterpret_cast<const uint32_t*>(cairo_image_surface_get_data(surface.get()));
        return {data, data + static_cast<size_t>(w) * static_cast<size_t>(h)};
    }

    ToolType tool = TOOL_NONE;
    InputDeviceClass deviceClass = INPUT_DEVICE_MOUSE;
    GdkModifierType state = GdkModifierType(0);
    GdkEventSequence* finger = nullptr;
    guint32 time = 1000;
    P last{};
    std::map<const Element*, std::string> named;
    std::string notes;
};

}  // namespace xoj::test
