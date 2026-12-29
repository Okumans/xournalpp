/*
 * Xournal++
 *
 * Which clicks on a selection choose the object the others are lined up with, and which presses mean something else.
 * From the events of the devices.
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>
#include <utility>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/align/AlignController.h"
#include "model/Shape.h"

#include "GestureTableFixture.h"

namespace {

using xoj::align::AlignTo;
using xoj::test::P;
using MP = xoj::util::Point<double>;

constexpr P B{100, 200};        ///< on the stroke "b", at the edge of the frame, which resizes
constexpr P C{100, 300};        ///< on the stroke "c", the same
constexpr P D{100, 250};        ///< on the stroke "d", in the middle
constexpr P BETWEEN{100, 225};  ///< in the frame, on nothing

class ChooseObjectGtk: public xoj::test::GestureTableFixture, public ::testing::WithParamInterface<InputDeviceClass> {
protected:
    void addElements() override {
        GestureTableFixture::addElements();
        named[addStroke(250)] = "d";
    }
    void start(ToolType type = TOOL_SMART_SELECT) {
        open(type, 1.0, false);
        again();
    }
    void again() {
        reset();
        selectAround({40, 170}, {230, 330});
        ASSERT_EQ(selected(), "bcd2");
        useDevice();
    }
    void useDevice() {
        deviceClass = GetParam();
        if (deviceClass == INPUT_DEVICE_TOUCHSCREEN) {
            control->getSettings()->setTouchDrawingEnabled(true);
            finger = reinterpret_cast<GdkEventSequence*>(1);
        }
    }

    /// Down there, a small way if it has one, up after so many milliseconds
    void tap(P at, double dx = 0, guint32 milliseconds = 100, guint button = 1) {
        send(BUTTON_PRESS_EVENT, at, button, finger);
        const guint32 down = time;
        if (dx != 0) {
            move({at.x + dx, at.y});
        }
        time = down + milliseconds - 50;  // send() adds 50
        send(BUTTON_RELEASE_EVENT, {at.x + dx, at.y}, button, finger);
        time += 1000;
    }

    void selectAll() {
        control->selectAllOnPage();
        pump();
    }

    /// The name of the chosen object
    std::string chosen() const {
        const EditSelection* selection = xournal->getSelection();
        if (!selection || !selection->getPinned()) {
            return "-";
        }
        for (const Element* e: selection->getElementsView()) {
            if (e->getSelectionBounds().y == selection->getPinned()->y) {
                const auto it = named.find(e);
                return it == named.end() ? "?" : it->second;
            }
        }
        return "??";
    }
    bool canUndo() const { return control->getUndoRedoHandler()->canUndo(); }
};

TEST_P(ChooseObjectGtk, aTapChoosesAndASecondOneNoLonger) {
    for (const ToolType type: {TOOL_SMART_SELECT, TOOL_SELECT_RECT, TOOL_SELECT_OBJECT}) {
        SCOPED_TRACE(static_cast<int>(type));
        if (!control) {
            start();
        }
        again();
        choose(tool = type);
        if (type != TOOL_SMART_SELECT) {
            selectAll();
        }
        const std::string all = selected();
        tap(B);
        EXPECT_EQ(chosen(), "b");
        EXPECT_EQ(control->getAlignController().offer().target, AlignTo::CHOSEN);
        tap(C);
        EXPECT_EQ(chosen(), "c");
        tap(BETWEEN);
        EXPECT_EQ(chosen(), "c") << "nothing is there";
        tap(C);
        EXPECT_EQ(chosen(), "-");
        EXPECT_EQ(selected(), all);
        EXPECT_FALSE(canUndo());
        tool = TOOL_SMART_SELECT;
        choose(tool);
    }
}

TEST_P(ChooseObjectGtk, aTapIsShortAndNearlyStill) {
    start();
    const double x = xournal->getSelection()->getRect().x;
    tap(D, 4, 240);
    EXPECT_EQ(chosen(), "d");
    EXPECT_DOUBLE_EQ(xournal->getSelection()->getRect().x, x) << "the little move is put back";
    EXPECT_FALSE(canUndo()) << "and no step";
    tap(D, 4, 260);
    EXPECT_EQ(chosen(), "d") << "too long: a drag, however short";
    EXPECT_NEAR(xournal->getSelection()->getRect().x, x + 4, 1e-9);
    EXPECT_TRUE(canUndo());

    again();
    tap(D, 6, 100);
    EXPECT_EQ(chosen(), "-") << "too far";
    EXPECT_NEAR(xournal->getSelection()->getRect().x, x + 6, 1e-9);
    EXPECT_TRUE(canUndo());

    // It is measured on the screen
    control->getZoomControl()->setZoom(2.0);
    pump();
    again();
    tap(D, 2, 100);
    EXPECT_EQ(chosen(), "d");
    tap(D, 3, 100);
    EXPECT_TRUE(canUndo());
}

/// Objects at the outside lie on the edge of the frame, where a drag resizes
TEST_P(ChooseObjectGtk, aTapOnTheEdgeOfTheFrameChoosesToo) {
    start();
    const double height = xournal->getSelection()->getRect().height;
    tap(B, 4);
    EXPECT_EQ(chosen(), "b");
    EXPECT_FALSE(canUndo());
    tap(C, 0, 260);
    EXPECT_EQ(chosen(), "b") << "too long";
    send(BUTTON_PRESS_EVENT, C, 1, finger);
    move({C.x, C.y + 20});
    move({C.x, C.y + 40});
    send(BUTTON_RELEASE_EVENT, {C.x, C.y + 40}, 1, finger);
    EXPECT_GT(xournal->getSelection()->getRect().height, height + 20) << "a drag resizes";
    EXPECT_EQ(control->getUndoRedoHandler()->undoDescription(), "Undo: Scale");
    EXPECT_EQ(chosen(), "b");
}

TEST_P(ChooseObjectGtk, otherPressesDoNotChoose) {
    start();
    for (const GdkModifierType keys: {GDK_CONTROL_MASK, GDK_SHIFT_MASK, GDK_ALT_MASK}) {
        SCOPED_TRACE(static_cast<int>(keys));
        state = keys;
        tap(B);
        EXPECT_EQ(chosen(), "-");
        EXPECT_EQ(selected(), "bcd2");
    }
    tap(D);
    EXPECT_EQ(chosen(), "-") << "Alt, also inside of the frame";
    state = GdkModifierType(0);
    if (GetParam() == INPUT_DEVICE_MOUSE) {
        tap(B, 0, 100, 3);
        tap(B, 0, 100, 2);
        EXPECT_EQ(chosen(), "-");
    }
    EXPECT_FALSE(canUndo());
}

TEST_P(ChooseObjectGtk, aCancelledPressDoesNotChoose) {
    start();
    press(D);
    move({D.x + 3, D.y});
    key(GDK_KEY_Escape);
    release({D.x + 3, D.y});
    EXPECT_EQ(chosen(), "-");
    EXPECT_FALSE(canUndo());
}

TEST_P(ChooseObjectGtk, oneObjectIsNotChosen) {
    start();
    control->clearSelection();
    finger = nullptr;
    deviceClass = INPUT_DEVICE_MOUSE;
    selectAround({40, 170}, {230, 230});
    ASSERT_EQ(selected(), "b2");
    useDevice();
    tap(B);
    EXPECT_EQ(chosen(), "-");
    tap(B, 4);
    EXPECT_TRUE(canUndo()) << "as before: a short drag";
}

TEST_P(ChooseObjectGtk, aDoubleClickOpensTheLabelAndLeavesNoneChosen) {
    if (GetParam() == INPUT_DEVICE_TOUCHSCREEN) {
        // There is no double press of a finger: these are two taps, and leave everything as it was
        start();
        tap(D);
        tap(D);
        EXPECT_EQ(chosen(), "-");
        return;
    }
    start();
    control->clearSelection();
    auto box = Shape::makeClosed(ShapeKind::Rectangle, xoj::shape::Frame{MP(310, 210), 100, 60, 0}, Color(0U),
                                 ShapeStyle{});
    edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(box)); });
    const auto doubleClick = [&](P at) {
        send(BUTTON_PRESS_EVENT, at, 1, finger);
        send(BUTTON_RELEASE_EVENT, at, 1, finger);
        send(BUTTON_PRESS_EVENT, at, 1, finger);
        send(BUTTON_2_PRESS_EVENT, at, 1, finger);
        send(BUTTON_RELEASE_EVENT, at, 1, finger);
        time += 1000;
    };
    for (const bool chosenBefore: {false, true}) {
        SCOPED_TRACE(chosenBefore);
        selectAll();
        if (chosenBefore) {
            tap({310, 210});
            EXPECT_EQ(chosen(), "?");
        }
        doubleClick({310, 210});
        EXPECT_NE(view->getTextEditor(), nullptr) << "the label";
        EXPECT_NE(control->getAlignController().offer().target, AlignTo::CHOSEN);
        control->clearSelectionEndText();
        pump();
        selectAll();
        EXPECT_EQ(chosen(), "-");
    }
}

INSTANTIATE_TEST_SUITE_P(Devices, ChooseObjectGtk,
                         ::testing::Values(INPUT_DEVICE_MOUSE, INPUT_DEVICE_PEN, INPUT_DEVICE_TOUCHSCREEN),
                         [](const auto& info) {
                             return info.param == INPUT_DEVICE_PEN         ? "pen" :
                                    info.param == INPUT_DEVICE_TOUCHSCREEN ? "touch" :
                                                                             "mouse";
                         });

}  // namespace
