/*
 * Xournal++
 *
 * A press on what is selected, with the buttons and keys held: a click, a click of a hand which is not quite still, or
 * a drag. From the events of the devices to the document.
 *
 * @license GNU GPLv2 or later
 */

#include <cmath>
#include <memory>
#include <string>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "model/LinkTarget.h"

#include "GestureTableFixture.h"

namespace {

using xoj::test::P;

struct CountingLink final: public LinkTarget {
    void follow(LinkNavigator&) const override { ++followed; }
    std::string describe(const PageNumbers&) const override { return {}; }
    void write(LinkWriter&, const PageNumbers&) const override {}
    bool isWithin(const PageNumbers&) const override { return true; }
    std::string toClipboardText() const override { return {}; }
    bool equals(const LinkTarget& other) const override { return &other == this; }
    mutable int followed = 0;
};

constexpr P B{100, 250};        ///< on the stroke "b"
constexpr P BETWEEN{100, 225};  ///< in the frame, on nothing

class SelectionPressGtk: public xoj::test::GestureTableFixture, public ::testing::WithParamInterface<InputDeviceClass> {
protected:
    /// "b" is in the middle of what is selected: a press on the edge of the frame resizes
    void addElements() override {
        GestureTableFixture::addElements();
        for (auto& [element, name]: named) {
            name = name == "b" ? "d" : name;
        }
        named[addStroke(250)] = "b";
    }
    /// "b" has a link
    void start() {
        open(TOOL_SMART_SELECT, 1.0, false);
        again();
    }
    void again() {
        reset();
        link = std::make_shared<CountingLink>();
        edit([&](const DocumentWrite&) {
            for (const auto& e: page->getSelectedLayer()->getElements()) {
                if (named[e.get()] == "b") {
                    e->setLink(link);
                    b = e.get();
                }
            }
        });
        selectAround({40, 170}, {230, 330});
        ASSERT_EQ(selected(), "dcb2");
        deviceClass = GetParam();
    }

    /// Press at `at` with the button, a motion if it is released elsewhere, release
    void pressAndRelease(P at, double dx, guint button = 1) {
        send(BUTTON_PRESS_EVENT, at, button);
        if (dx != 0) {
            move({at.x + dx / 2, at.y});
            move({at.x + dx, at.y});
        }
        send(BUTTON_RELEASE_EVENT, {at.x + dx, at.y}, button);
    }

    /// How far "b" has moved, the number of elements on the layer, the links followed, the last undo step
    std::string result() const {
        const int moved = static_cast<int>(std::lround(b->getSnappedBounds().x - 60));
        auto& undo = *control->getUndoRedoHandler();
        return std::to_string(moved) + " " + std::to_string(elementCount()) + " " + std::to_string(link->followed) +
               " " + (undo.canUndo() ? undo.undoDescription() : "-");
    }

    std::shared_ptr<CountingLink> link;
    const Element* b = nullptr;
};

TEST_P(SelectionPressGtk, whatAPressDoes) {
    // A pen has its buttons as well: with this setting they work without the tip, as those of the mouse
    constexpr auto NONE = GdkModifierType(0);
    constexpr auto CTRL_SHIFT = GdkModifierType(GDK_CONTROL_MASK | GDK_SHIFT_MASK);
    struct Row {
        const char* name;
        P at;
        double dx;
        guint button;
        GdkModifierType keys;
        const char* expected;
    };
    const Row rows[] = {
            {"drag", B, 40, 1, NONE, "40 3 0 Undo: Move"},
            {"click beside the elements", BETWEEN, 0, 1, NONE, "0 3 0 -"},

            {"Ctrl, click", B, 0, 1, GDK_CONTROL_MASK, "0 3 1 -"},
            {"Ctrl, not quite still", B, 4, 1, GDK_CONTROL_MASK, "4 3 1 Undo: Move"},
            {"Ctrl, too far for a click", B, 6, 1, GDK_CONTROL_MASK, "6 3 0 Undo: Move"},
            {"Ctrl+Shift, click", B, 0, 1, CTRL_SHIFT, "0 3 1 -"},

            {"Shift, click", B, 0, 1, GDK_SHIFT_MASK, "0 3 0 -"},
            {"Shift, drag", B, 40, 1, GDK_SHIFT_MASK, "40 3 0 Undo: Move"},

            {"right click", B, 0, 3, NONE, "0 3 0 -"},
            {"right click, not quite still", B, 4, 3, NONE, "0 3 0 -"},
            {"right drag", B, 40, 3, NONE, "0 6 0 Undo: Move"},
            {"Ctrl, right click", B, 4, 3, GDK_CONTROL_MASK, "0 3 1 -"},
            {"Ctrl, right drag", B, 40, 3, GDK_CONTROL_MASK, "0 6 0 Undo: Move"},
    };
    start();
    control->getSettings()->setInputSystemTPCButtonEnabled(true);
    for (const Row& row: rows) {
        SCOPED_TRACE(row.name);
        again();
        control->getSettings()->setInputSystemTPCButtonEnabled(true);
        state = row.keys;
        pressAndRelease(row.at, row.dx, row.button);
        EXPECT_EQ(result(), row.expected);
        EXPECT_FALSE(xournal->getSelection()->isMoving());
    }
}

/// Ctrl+click has no time limit
TEST_P(SelectionPressGtk, aSlowCtrlClickFollowsTheLinkToo) {
    start();
    state = GDK_CONTROL_MASK;
    press(B);
    time += 2000;
    release(B);
    EXPECT_EQ(result(), "0 3 1 -");
}

/// What one press was to do is not left for the next
TEST_P(SelectionPressGtk, aCancelledPressLeavesNothing) {
    for (const guint button: {1U, 3U}) {
        if (control) {
            again();
        } else {
            start();
        }
        control->getSettings()->setInputSystemTPCButtonEnabled(true);
        state = GDK_CONTROL_MASK;
        send(BUTTON_PRESS_EVENT, B, button);
        xournal->cancelActiveToolInput();
        send(BUTTON_RELEASE_EVENT, B, button);
        state = GdkModifierType(0);
        pressAndRelease(B, 0);
        EXPECT_EQ(result(), "0 3 0 -");
        pressAndRelease(B, 40);
        EXPECT_EQ(result(), "40 3 0 Undo: Move");
    }
}

INSTANTIATE_TEST_SUITE_P(Devices, SelectionPressGtk, ::testing::Values(INPUT_DEVICE_MOUSE, INPUT_DEVICE_PEN),
                         [](const auto& info) { return info.param == INPUT_DEVICE_PEN ? "pen" : "mouse"; });

}  // namespace
