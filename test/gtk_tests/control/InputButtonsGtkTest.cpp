/*
 * Xournal++
 *
 * Which tool is active while several buttons of a device are pressed and released, in any order
 *
 * @license GNU GPLv2 or later
 */

#include <optional>
#include <string>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/ToolHandler.h"
#include "control/settings/ButtonConfig.h"
#include "gui/inputdevices/InputContext.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/widgets/XournalWidget.h"

#include "ToolFixture.h"

namespace {

class InputButtonsGtk: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
        for (Button b: {BUTTON_MOUSE_MIDDLE, BUTTON_MOUSE_RIGHT, BUTTON_STYLUS_ONE, BUTTON_STYLUS_TWO}) {
            *control->getSettings()->getButtonConfig(b) =
                    ButtonConfig(TOOL_HAND, std::nullopt, TOOL_SIZE_NONE, DRAWING_TYPE_DONT_CHANGE, ERASER_TYPE_NONE);
        }
        control->getToolHandler()->loadButtonSettings();
        choose(TOOL_PEN);
    }
    void TearDown() override {
        if (control) {
            tearDown();
        }
    }

    /// An event as the canvas gets it, at page coordinates (zoom 1)
    void send(InputEventType type, guint button, double x) {
        auto* input = GTK_XOURNAL(xournal->getWidget())->input;
        const auto origin = view->getPixelPosition();
        InputEvent e;
        e.type = type;
        e.device = gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(xournal->getWidget())));
        e.deviceId = device;
        e.timestamp = time += 50;
        e.relative = {origin.x + x, origin.y + 200.0};
        e.absolute = e.relative;
        e.button = button;
        e.deviceName = "test device";
        e.deviceClass = deviceClass;
        if (deviceClass == INPUT_DEVICE_PEN) {
            input->dispatchStylusEventForTest(e);
        } else {
            input->dispatchMouseEventForTest(e);
        }
        pump();
    }

    /// Presses the second button during a stroke, and releases the first one before it
    void releaseInTheOrderOfThePresses(guint second) {
        SCOPED_TRACE("button " + std::to_string(second));
        send(BUTTON_PRESS_EVENT, 1, 100);
        send(MOTION_EVENT, 0, 150);
        send(BUTTON_PRESS_EVENT, second, 150);
        send(BUTTON_RELEASE_EVENT, 1, 150);
        send(MOTION_EVENT, 0, 160);
        EXPECT_EQ(tool(), TOOL_HAND) << "the second button is still held";
        send(BUTTON_RELEASE_EVENT, second, 160);
        EXPECT_EQ(tool(), TOOL_PEN) << "no button is held";
    }

    ToolType tool() const { return control->getToolHandler()->getToolType(); }
    size_t strokes() const { return page->getSelectedLayer()->getElementsView().size(); }

    InputDeviceClass deviceClass = INPUT_DEVICE_MOUSE;
    guint32 time = 1000;
};

TEST_F(InputButtonsGtk, theMouseGetsItsToolBackWhenTheLastButtonIsReleased) {
    releaseInTheOrderOfThePresses(2);
    releaseInTheOrderOfThePresses(3);

    // The next drag draws
    const size_t before = strokes();
    send(BUTTON_PRESS_EVENT, 1, 200);
    send(MOTION_EVENT, 0, 250);
    send(MOTION_EVENT, 0, 300);
    send(BUTTON_RELEASE_EVENT, 1, 300);
    EXPECT_EQ(strokes(), before + 1);
}

TEST_F(InputButtonsGtk, aStylusGetsItsToolBackWhenTheLastButtonIsReleased) {
    deviceClass = INPUT_DEVICE_PEN;
    for (bool buttonIsTip: {false, true}) {
        SCOPED_TRACE(buttonIsTip ? "a button counts as the tip" : "a button changes the tool");
        control->getSettings()->setInputSystemTPCButtonEnabled(buttonIsTip);
        releaseInTheOrderOfThePresses(2);
        releaseInTheOrderOfThePresses(3);
    }
}

}  // namespace
