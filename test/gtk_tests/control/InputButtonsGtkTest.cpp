/*
 * Xournal++
 *
 * Which tool is active while several buttons of a device are pressed and released, in any order
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../PageViewTestPeer.h"
#include "control/ToolHandler.h"
#include "control/settings/ButtonConfig.h"
#include "gui/inputdevices/InputContext.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/inputdevices/TouchDrawingInputHandler.h"
#include "gui/widgets/XournalWidget.h"
#include "model/DocumentWrite.h"
#include "model/Link.h"
#include "undo/UndoRedoHandler.h"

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

/// A text being written and the popover of a link outlive the button: their tool is the chosen one afterwards. Other
/// tools go back
TEST_F(InputButtonsGtk, onlyAButtonSetToTextOrLinkLeavesItsToolChosen) {
    for (InputDeviceClass source: {INPUT_DEVICE_MOUSE, INPUT_DEVICE_PEN}) {
        deviceClass = source;
        for (ToolType type: {TOOL_HAND, TOOL_TEXT, TOOL_LINK}) {
            SCOPED_TRACE(std::string(toolTypeToString(type)) + (source == INPUT_DEVICE_PEN ? " pen" : " mouse"));
            choose(TOOL_PEN);
            const Button button = source == INPUT_DEVICE_PEN ? BUTTON_STYLUS_ONE : BUTTON_MOUSE_RIGHT;
            *control->getSettings()->getButtonConfig(button) =
                    ButtonConfig(type, std::nullopt, TOOL_SIZE_NONE, DRAWING_TYPE_DONT_CHANGE, ERASER_TYPE_NONE);
            control->getToolHandler()->loadButtonSettings();
            const guint number = source == INPUT_DEVICE_PEN ? 2 : 3;
            send(BUTTON_PRESS_EVENT, number, 100);
            send(BUTTON_RELEASE_EVENT, number, 100);
            EXPECT_EQ(control->getToolHandler()->getToolbarToolType(), type == TOOL_HAND ? TOOL_PEN : type);
            xournal->endTextAllPages();
        }
    }
}

/// Else nobody could reach the button in the popover which edits the link
TEST_F(InputButtonsGtk, thePopoverOfALinkOutlivesTheButtonWhichOpenedIt) {
    edit([&](const DocumentWrite& write) {
        auto link = std::make_unique<Link>();
        link->setText("A link");
        link->move(80, 195);
        page->getSelectedLayer()->addElement(write, std::move(link));
    });
    page->firePageChanged();
    *control->getSettings()->getButtonConfig(BUTTON_MOUSE_RIGHT) =
            ButtonConfig(TOOL_LINK, std::nullopt, TOOL_SIZE_NONE, DRAWING_TYPE_DONT_CHANGE, ERASER_TYPE_NONE);
    control->getToolHandler()->loadButtonSettings();
    send(BUTTON_PRESS_EVENT, 3, 90);
    send(BUTTON_RELEASE_EVENT, 3, 90);
    EXPECT_TRUE(PageViewTestPeer::linkIsSelected(view));
}

TEST_F(InputButtonsGtk, aButtonSetToSelectObjectSelectsAndOneSetToLinkAsksForALink) {
    auto right = [&](ToolType type, double x) {
        *control->getSettings()->getButtonConfig(BUTTON_MOUSE_RIGHT) =
                ButtonConfig(type, std::nullopt, TOOL_SIZE_NONE, DRAWING_TYPE_DONT_CHANGE, ERASER_TYPE_NONE);
        control->getToolHandler()->loadButtonSettings();
        send(BUTTON_PRESS_EVENT, 3, x);
        send(BUTTON_RELEASE_EVENT, 3, x);
        EXPECT_EQ(tool(), type == TOOL_LINK ? TOOL_LINK : TOOL_PEN);
    };
    addStroke(200);
    right(TOOL_SELECT_OBJECT, 100);
    EXPECT_NE(xournal->getSelection(), nullptr);
    control->clearSelection();

    auto dialogs = [] {
        int shown = 0;
        GListModel* windows = gtk_window_get_toplevels();
        for (guint i = 0; i < g_list_model_get_n_items(windows); i++) {
            auto* w = static_cast<GtkWidget*>(g_list_model_get_item(windows, i));
            g_object_unref(w);
            shown += gtk_widget_get_visible(w) ? 1 : 0;
        }
        return shown;
    };
    const int before = dialogs();
    right(TOOL_LINK, 400);
    EXPECT_EQ(dialogs(), before + 1) << "the dialog for a new link stays open after the release";
}

TEST_F(InputButtonsGtk, touchDrawingIgnoresPalmDuringPenMoveAndEraserGestures) {
    auto* input = GTK_XOURNAL(xournal->getWidget())->input;
    control->getSettings()->setTouchDrawingEnabled(true);
    *control->getSettings()->getButtonConfig(BUTTON_ERASER) = ButtonConfig(
            TOOL_ERASER, std::nullopt, TOOL_SIZE_NONE, DRAWING_TYPE_DONT_CHANGE, ERASER_TYPE_DELETE_STROKE);
    control->getToolHandler()->loadButtonSettings();

    auto* seat = gdk_display_get_default_seat(gtk_widget_get_display(xournal->getWidget()));
    GdkDevice* penDev = gdk_seat_get_pointer(seat);
    GdkDevice* touchDev = gdk_seat_get_keyboard(seat);

    auto sendAt = [&](InputDeviceClass cls, InputEventType type, double x, double y, guint button = 1,
                      GdkEventSequence* seq = nullptr) {
        const auto origin = view->getPixelPosition();
        InputEvent e;
        e.type = type;
        e.device = (cls == INPUT_DEVICE_TOUCHSCREEN) ? touchDev : penDev;
        e.deviceId = DeviceId(e.device);
        e.timestamp = time += 20;
        e.relative = {origin.x + x, origin.y + y};
        e.absolute = e.relative;
        e.button = (type == MOTION_EVENT) ? 0 : button;
        e.pressure = Point::NO_PRESSURE;
        e.deviceName = (cls == INPUT_DEVICE_TOUCHSCREEN) ? "test touch" : "test pen";
        e.deviceClass = cls;
        e.sequence = seq;
        const bool handled = input->dispatchStylusEventForTest(e);
        pump();
        return handled;
    };

    auto* seq1 = reinterpret_cast<GdkEventSequence*>(0x10);
    auto* seq2 = reinterpret_cast<GdkEventSequence*>(0x20);

    auto clearPage = [&]() {
        control->clearSelectionEndText();
        edit([&](const DocumentWrite& write) {
            Layer* layer = page->getSelectedLayer();
            while (layer->getElementsView().size() > 0) {
                layer->removeElement(write, layer->getElementsView().back());
            }
        });
        control->getUndoRedoHandler()->clearContents();
    };

    // 1. Pen drags a selection while palm touches outside the selection (press+release during drag,
    //    and also press during drag + release after pen lift).
    for (bool liftAfterPen: {false, true}) {
        SCOPED_TRACE(liftAfterPen ? "palm lifts after pen" : "palm lifts during pen drag");
        clearPage();

        choose(TOOL_PEN);
        sendAt(INPUT_DEVICE_PEN, BUTTON_PRESS_EVENT, 100, 100);
        sendAt(INPUT_DEVICE_PEN, MOTION_EVENT, 200, 100);
        sendAt(INPUT_DEVICE_PEN, BUTTON_RELEASE_EVENT, 200, 100);
        ASSERT_EQ(strokes(), 1u);

        choose(TOOL_SELECT_RECT);
        sendAt(INPUT_DEVICE_PEN, BUTTON_PRESS_EVENT, 80, 80);
        sendAt(INPUT_DEVICE_PEN, MOTION_EVENT, 220, 130);
        sendAt(INPUT_DEVICE_PEN, BUTTON_RELEASE_EVENT, 220, 130);
        ASSERT_NE(xournal->getSelection(), nullptr);

        // Start dragging selection downward with pen
        sendAt(INPUT_DEVICE_PEN, BUTTON_PRESS_EVENT, 150, 100);
        sendAt(INPUT_DEVICE_PEN, MOTION_EVENT, 150, 150);

        // Resting palm lands outside the selection
        sendAt(INPUT_DEVICE_TOUCHSCREEN, BUTTON_PRESS_EVENT, 400, 400, 1, seq1);
        sendAt(INPUT_DEVICE_TOUCHSCREEN, MOTION_EVENT, 420, 420, 0, seq1);
        if (!liftAfterPen) {
            sendAt(INPUT_DEVICE_TOUCHSCREEN, BUTTON_RELEASE_EVENT, 420, 420, 1, seq1);
        }

        // Pen finishes moving selection to y=200
        sendAt(INPUT_DEVICE_PEN, MOTION_EVENT, 150, 200);
        sendAt(INPUT_DEVICE_PEN, BUTTON_RELEASE_EVENT, 150, 200);
        if (liftAfterPen) {
            sendAt(INPUT_DEVICE_TOUCHSCREEN, BUTTON_RELEASE_EVENT, 420, 420, 1, seq1);
        }

        control->clearSelectionEndText();
        pump();
        ASSERT_EQ(strokes(), 1u) << "palm must not draw or lose the moved stroke";
        const auto box = page->getSelectedLayer()->getElementsView().front()->getBoundingBox();
        EXPECT_NEAR(box.y, 200.0, 10.0) << "selection move must not be cancelled by palm";
        EXPECT_EQ(control->getUndoRedoHandler()->undoDescription(), "Undo: Move");
    }

    // 2. Pen eraser end erases two strokes while palm touches down in between
    {
        clearPage();
        addStroke(100);
        addStroke(200);
        ASSERT_EQ(strokes(), 2u);

        choose(TOOL_PEN);
        sendAt(INPUT_DEVICE_ERASER, BUTTON_PRESS_EVENT, 150, 100);
        sendAt(INPUT_DEVICE_ERASER, MOTION_EVENT, 150, 110);
        // Palm lands and lifts during erase
        sendAt(INPUT_DEVICE_TOUCHSCREEN, ENTER_EVENT, 400, 400, 0, seq1);
        sendAt(INPUT_DEVICE_TOUCHSCREEN, BUTTON_PRESS_EVENT, 400, 400, 1, seq1);
        sendAt(INPUT_DEVICE_TOUCHSCREEN, MOTION_EVENT, 420, 420, 0, seq1);
        sendAt(INPUT_DEVICE_TOUCHSCREEN, BUTTON_RELEASE_EVENT, 420, 420, 1, seq1);
        // Eraser end continues to second stroke and lifts
        sendAt(INPUT_DEVICE_ERASER, MOTION_EVENT, 150, 200);
        sendAt(INPUT_DEVICE_ERASER, BUTTON_RELEASE_EVENT, 150, 200);
        EXPECT_EQ(strokes(), 0u) << "palm must not stop eraser-end erase or draw a stroke";
    }

    // 3. No pen down: fresh touch drawing works, and two-finger touch cancels single-finger stroke for zoom
    {
        clearPage();
        choose(TOOL_PEN);
        sendAt(INPUT_DEVICE_TOUCHSCREEN, BUTTON_PRESS_EVENT, 100, 300, 1, seq1);
        sendAt(INPUT_DEVICE_TOUCHSCREEN, MOTION_EVENT, 200, 300, 0, seq1);
        sendAt(INPUT_DEVICE_TOUCHSCREEN, BUTTON_RELEASE_EVENT, 200, 300, 1, seq1);
        EXPECT_EQ(strokes(), 1u) << "touch drawing must still work when no pen is down";

        // Second finger during touch stroke cancels the touch stroke and yields to zoom handler
        auto* td = input->getTouchDrawingHandlerForTest();
        ASSERT_NE(td, nullptr);
        InputEvent p1{};
        p1.type = BUTTON_PRESS_EVENT;
        p1.device = touchDev;
        p1.deviceId = DeviceId(touchDev);
        p1.deviceName = "test touch";
        p1.timestamp = time += 20;
        p1.relative = {view->getPixelPosition().x + 100.0, view->getPixelPosition().y + 350.0};
        p1.absolute = p1.relative;
        p1.button = 1;
        p1.deviceClass = INPUT_DEVICE_TOUCHSCREEN;
        p1.sequence = seq1;
        td->handle(p1);
        InputEvent p2 = p1;
        p2.sequence = seq2;
        p2.relative.x += 50;
        p2.absolute.x += 50;
        EXPECT_FALSE(td->handle(p2)) << "second finger must yield to two-finger zoom when no pen is down";
        p1.type = BUTTON_RELEASE_EVENT;
        p2.type = BUTTON_RELEASE_EVENT;
        td->handle(p2);
        td->handle(p1);
        EXPECT_EQ(strokes(), 1u) << "two-finger touch must cancel the incipient touch stroke";
    }

    // 4. Pen drawing a freehand stroke while palm touches down: palm starts nothing and does not cancel pen
    {
        clearPage();
        choose(TOOL_PEN);
        sendAt(INPUT_DEVICE_PEN, BUTTON_PRESS_EVENT, 100, 100);
        sendAt(INPUT_DEVICE_PEN, MOTION_EVENT, 150, 100);
        sendAt(INPUT_DEVICE_TOUCHSCREEN, BUTTON_PRESS_EVENT, 400, 400, 1, seq1);
        sendAt(INPUT_DEVICE_TOUCHSCREEN, MOTION_EVENT, 450, 450, 0, seq1);
        sendAt(INPUT_DEVICE_TOUCHSCREEN, BUTTON_RELEASE_EVENT, 450, 450, 1, seq1);
        sendAt(INPUT_DEVICE_PEN, MOTION_EVENT, 200, 100);
        sendAt(INPUT_DEVICE_PEN, BUTTON_RELEASE_EVENT, 200, 100);
        EXPECT_EQ(strokes(), 1u) << "palm must not start a touch stroke or cancel the pen stroke";
    }
}

TEST_F(InputButtonsGtk, theRightButtonCopiesASelectionOnlyWhenItIsDragged) {
    addStroke(200);
    choose(TOOL_SELECT_RECT);
    send(BUTTON_PRESS_EVENT, 1, 40);
    send(MOTION_EVENT, 0, 240);
    send(BUTTON_RELEASE_EVENT, 1, 240);
    ASSERT_NE(xournal->getSelection(), nullptr);
    auto* undo = control->getUndoRedoHandler();
    undo->clearContents();

    for (bool stylus: {false, true}) {
        SCOPED_TRACE(stylus ? "pen button" : "right mouse button");
        deviceClass = stylus ? INPUT_DEVICE_PEN : INPUT_DEVICE_MOUSE;
        const guint button = stylus ? 3 : 1;
        if (stylus) {
            control->getSettings()->setInputSystemTPCButtonEnabled(false);
        }
        // A click, and one of a hand which is not quite still
        for (double jitter: {0.0, 2.0}) {
            SCOPED_TRACE("moved by " + std::to_string(jitter));
            if (stylus) {
                send(BUTTON_PRESS_EVENT, button, 130);
                send(BUTTON_PRESS_EVENT, 1, 130);
            } else {
                send(BUTTON_PRESS_EVENT, 3, 130);
            }
            send(MOTION_EVENT, 0, 130 + jitter);
            if (stylus) {
                send(BUTTON_RELEASE_EVENT, 1, 130 + jitter);
                send(BUTTON_RELEASE_EVENT, button, 130 + jitter);
            } else {
                send(BUTTON_RELEASE_EVENT, 3, 130 + jitter);
            }
            ASSERT_NE(xournal->getSelection(), nullptr);
            EXPECT_FALSE(undo->canUndo()) << undo->undoDescription();
            EXPECT_EQ(xournal->getSelection()->getElementsView().size(), 1u);
        }
    }

    // A drag takes a copy along, and leaves the original where it is
    deviceClass = INPUT_DEVICE_MOUSE;
    send(BUTTON_PRESS_EVENT, 3, 130);
    send(MOTION_EVENT, 0, 160);
    send(MOTION_EVENT, 0, 430);
    send(BUTTON_RELEASE_EVENT, 3, 430);
    control->clearSelectionEndText();
    pump();
    ASSERT_EQ(strokes(), 2u);
    std::vector<double> left;
    for (const Element* e: page->getSelectedLayer()->getElementsView()) {
        left.push_back(e->getBoundingBox().x);
    }
    std::sort(left.begin(), left.end());
    EXPECT_NEAR(left[0], 58.0, 1.0);
    EXPECT_NEAR(left[1], 358.0, 1.0) << "the copy has moved as far as the pointer";
}

}  // namespace
