/*
 * Xournal++
 *
 * The tools which select with one press or drag (box and lasso, on one layer or all; select object; Smart Select over a
 * page without PDF text there), followed from
 * the events of the devices to what is selected in the end. After every case the pen must draw again: a gesture which
 * does not end would hang the canvas.
 *
 * The table was recorded when the page view did all this itself. The page has three strokes: "a" at y = 100 on the
 * lower layer, "b" (y = 200) and "c" (y = 300) on the upper one, which is the active layer.
 *
 * @license GNU GPLv2 or later
 */

#include <array>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

#include <cairo.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../PageViewTestPeer.h"
#include "control/PageBackgroundChangeController.h"
#include "control/ToolHandler.h"
#include "control/settings/ButtonConfig.h"
#include "control/settings/CanvasColors.h"
#include "gui/inputdevices/InputContext.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/scroll/ScrollHandling.h"
#include "gui/widgets/XournalWidget.h"
#include "model/DocumentWrite.h"
#include "undo/UndoRedoHandler.h"
#include "util/Color.h"
#include "util/raii/CairoWrappers.h"

#include "GestureTableFixture.h"
#include "WaitFor.h"

namespace {

constexpr std::array<ToolType, 6> TOOLS{
        TOOL_SELECT_RECT,   TOOL_SELECT_REGION, TOOL_SELECT_MULTILAYER_RECT, TOOL_SELECT_MULTILAYER_REGION,
        TOOL_SELECT_OBJECT, TOOL_SMART_SELECT};

using xoj::test::P;

class SelectGesturesGtk: public xoj::test::GestureTableFixture {};

constexpr P B{150, 200};                ///< on the stroke "b"
constexpr P NOTHING{400, 450};          ///< on no element
constexpr P B1{40, 170}, B2{230, 230};  ///< around "b"
constexpr P C1{40, 270}, C2{230, 330};  ///< around "c"


class SelectGesturesTable: public SelectGesturesGtk, public ::testing::WithParamInterface<std::tuple<size_t, double>> {
protected:
    void addShift() { state = GDK_SHIFT_MASK; }
    void noShift() { state = GdkModifierType(0); }

    /// The button is pressed over the page, then the tip, and both are released
    void buttonWhileHovering(bool buttonIsTip, bool buttonHasTheTool) {
        setButtons(buttonIsTip, buttonHasTheTool);
        if (buttonHasTheTool) {
            choose(TOOL_PEN);
        }
        const P from = tool == TOOL_SELECT_OBJECT ? B : B1;
        move(from);
        send(BUTTON_PRESS_EVENT, from, 2);
        move({60, 175});
        send(BUTTON_PRESS_EVENT, {60, 175}, 1);
        move({B2.x, B1.y});
        move(B2);
        move({B1.x, B2.y});
        move(isBox() ? B2 : P{B1.x, B2.y});
        send(BUTTON_RELEASE_EVENT, isBox() ? B2 : P{B1.x, B2.y}, 1);
        note();
        send(BUTTON_RELEASE_EVENT, isBox() ? B2 : P{B1.x, B2.y}, 2);
        if (buttonHasTheTool) {
            choose(tool);
        }
    }
    /// The button is pressed in the middle of a drag of the tip
    void buttonWhileDragging(bool buttonIsTip) {
        setButtons(buttonIsTip, false);
        dragAround(B1, B2);
        send(BUTTON_PRESS_EVENT, last, 2);
        note();
        move({last.x + 5, last.y + 60});
        send(BUTTON_RELEASE_EVENT, {last.x + 5, last.y + 60}, 2);
        note();
        release({last.x + 5, last.y + 60});
    }

    /// The stroke "b" lies partly beside the page, on its left
    void hangOver() {
        edit([&](const DocumentWrite&) {
            for (const auto& e: page->getSelectedLayer()->getElements()) {
                if (named[e.get()] == "b") {
                    e->move(-100, 0);
                }
            }
        });
    }

    void twoFingers() {
        control->getSettings()->setTouchDrawingEnabled(true);
        deviceClass = INPUT_DEVICE_TOUCHSCREEN;
        auto* first = reinterpret_cast<GdkEventSequence*>(0x10);
        auto* second = reinterpret_cast<GdkEventSequence*>(0x20);
        finger = first;
        dragAround(B1, B2);
        note();
        finger = second;
        press(NOTHING);
        note();
        move({NOTHING.x + 30, NOTHING.y});
        finger = first;
        move({last.x + 30, last.y});
        finger = second;
        release(NOTHING);
        finger = first;
        release(last);
        control->getSettings()->setTouchDrawingEnabled(false);
    }
};

/// Set XOPP_RECORD to print the results instead of comparing them
TEST_P(SelectGesturesTable, whatIsSelected) {
    struct Row {
        const char* name;
        std::function<void()> run;
        /// In the order of TOOLS
        std::array<const char*, 6> expected;
    };
    const std::vector<Row> rows{
#include "SelectGesturesTable.inc"
    };
    const auto [toolIndex, zoom] = GetParam();
    const bool record = std::getenv("XOPP_RECORD") != nullptr;
    open(TOOLS[toolIndex], zoom);
    for (const Row& row: rows) {
        SCOPED_TRACE(row.name);
        reset();
        row.run();
        const std::string actual = finish();
        if (record) {
            std::cout << "ROW|" << zoom << "|" << toolIndex << "|" << row.name << "|" << actual << std::endl;
        } else {
            EXPECT_EQ(actual, row.expected[toolIndex]);
        }
    }
}

INSTANTIATE_TEST_SUITE_P(Tools, SelectGesturesTable,
                         ::testing::Combine(::testing::Range(size_t{0}, TOOLS.size()), ::testing::Values(1.0, 3.0)),
                         [](const auto& info) {
                             return std::string(toolTypeToString(TOOLS[std::get<0>(info.param)])) + "AtZoom" +
                                    std::to_string(static_cast<int>(std::get<1>(info.param)));
                         });

/// Scrolling may make another page current while the button is down. What is selected, and its layer, stay with the
/// page the gesture is on; the other page has fewer layers, so its layer number must not change
class SelectGesturesOtherPage: public SelectGesturesGtk, public ::testing::WithParamInterface<ToolType> {};

TEST_P(SelectGesturesOtherPage, currentAtTheRelease) {
    open(GetParam(), 1.0);
    reset();
    const PageRef other = control->getDocument()->getPage(1);
    ASSERT_EQ(other->getLayerCount(), 1U);
    ASSERT_EQ(page->getSelectedLayerId(), 2U);
    const bool tap = GetParam() == TOOL_SELECT_MULTILAYER_RECT || GetParam() == TOOL_SELECT_MULTILAYER_REGION;
    if (tap) {
        press({150, 100});  // on "a", on the lower layer
    } else {
        dragAround(B1, B2);
    }
    control->firePageSelected(other);
    release(tap ? P{150, 100} : last);
    EXPECT_EQ(selected(), tap ? "a1" : "b2");
    EXPECT_EQ(other->getSelectedLayerId(), 1U);
    EXPECT_EQ(other->getSelectedLayer(), other->getLayers().front());
}

INSTANTIATE_TEST_SUITE_P(Tools, SelectGesturesOtherPage,
                         ::testing::Values(TOOL_SELECT_RECT, TOOL_SELECT_REGION, TOOL_SELECT_MULTILAYER_RECT,
                                           TOOL_SELECT_MULTILAYER_REGION),
                         [](const auto& info) { return std::string(toolTypeToString(info.param)); });

/// What a box or lasso looks like while it is drawn, and that nothing of it is left, however it ends
class SelectGesturesPicture: public SelectGesturesGtk, public ::testing::WithParamInterface<double> {
protected:
    void runAt(double zoom) {
        const std::vector<std::pair<const char*, std::function<void()>>> ends{
                {"release", [&] { release(last); }},
                {"Escape", [&] { key(GDK_KEY_Escape); }},
                {"cancel", [&] { view->onSequenceCancelEvent(device); }},
                {"another tool", [&] { choose(TOOL_HAND); }},
        };
        open(TOOL_SELECT_RECT, zoom);
        reset();
        // The strokes were added one after the other: with the last one the page is painted for good
        auto painted = [&](P at) {
            const auto shown = picture();
            const auto row = static_cast<size_t>(at.y * zoom) * static_cast<size_t>(view->getDisplayWidth());
            return shown[row + static_cast<size_t>(at.x * zoom)] != shown[row + static_cast<size_t>(300 * zoom)];
        };
        ASSERT_TRUE(xoj::test::waitFor([&] {
            return PageViewTestPeer::isRendered(view) && PageViewTestPeer::bufferZoom(view) == zoom &&
                   painted({150, 100}) && painted(B) && painted({150, 300});
        }));
        for (ToolType type: TOOLS) {
            for (const auto& [name, end]: ends) {
                SCOPED_TRACE(std::string(toolTypeToString(type)) + " " + name + " zoom " + std::to_string(zoom));
                tool = type;
                choose(type);
                const auto before = picture();
                // Larger first: what the box gives up has to go too
                dragAround({260, 380}, {420, 520});
                move({400, 500});
                std::vector<P> outline;
                if (type == TOOL_SELECT_OBJECT) {
                    // Draws nothing
                } else if (isBox()) {
                    outline = {{260, 380}, {260, 500}, {400, 500}, {400, 380}};
                } else {
                    outline = {{260, 380}, {420, 380}, {420, 520}, {260, 520}, {400, 500}};
                }
                const auto expected = picture([&](cairo_t* cr) {
                    // A picture of the canvas without the gesture, and the outline over it
                    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
                    xoj::util::CairoSurfaceSPtr old(
                            cairo_image_surface_create_for_data(
                                    reinterpret_cast<unsigned char*>(const_cast<uint32_t*>(before.data())),
                                    CAIRO_FORMAT_ARGB32, view->getDisplayWidth(), view->getDisplayHeight(),
                                    view->getDisplayWidth() * 4),
                            xoj::util::adopt);
                    cairo_set_source_surface(cr, old.get(), 0, 0);
                    cairo_paint(cr);
                    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
                    if (outline.empty()) {
                        return;
                    }
                    cairo_scale(cr, zoom, zoom);
                    cairo_set_line_width(cr, 1 / zoom);
                    const Color color = control->getSettings()->getCanvasColor(CanvasRole::Selection);
                    for (const P& p: outline) {
                        cairo_line_to(cr, p.x, p.y);
                    }
                    cairo_close_path(cr);
                    Util::cairo_set_source_rgbi(cr, color);
                    cairo_stroke_preserve(cr);
                    Util::cairo_set_source_rgbi(cr, color, CanvasColors::fillAlpha(CanvasRole::Selection));
                    cairo_fill(cr);
                });
                EXPECT_EQ(expected != before, type != TOOL_SELECT_OBJECT);
                EXPECT_TRUE(picture() == expected) << "the outline looks different";
                last = {400, 500};
                end();
                EXPECT_FALSE(view->hasOverlayViews());
                EXPECT_TRUE(picture() == before) << "something is left";
                EXPECT_EQ(xournal->getSelection(), nullptr);
            }
        }
    }
};

TEST_P(SelectGesturesPicture, whileItRunsAndAfter) { runAt(GetParam()); }

INSTANTIATE_TEST_SUITE_P(Zooms, SelectGesturesPicture, ::testing::Values(1.0, 3.0),
                         [](const auto& info) { return "zoom" + std::to_string(static_cast<int>(info.param)); });

/// The canvas composes only the part of the page under the outline again
TEST_F(SelectGesturesGtk, theOutlineSaysWhereItIs) {
    for (ToolType type: {TOOL_SELECT_RECT, TOOL_SELECT_REGION, TOOL_SMART_SELECT}) {
        SCOPED_TRACE(toolTypeToString(type));
        if (!control) {
            open(type, 2.0);
        }
        tool = type;
        reset();
        dragAround({260, 380}, {420, 520});
        const Range area = view->getOverlayBoundsInLayout({0, 0}, 2.0);
        EXPECT_LE(area.minX, 520);
        EXPECT_LE(area.minY, 760);
        EXPECT_GE(area.maxX, 840);
        EXPECT_GE(area.maxY, 1040);
        EXPECT_LT(area.getWidth(), 320 + 20);
        EXPECT_LT(area.getHeight(), 280 + 20);
        release(last);
    }
}

/// Smart Select: with Shift, a click adds to the selection what is under the pointer, also inside the frame
TEST_F(SelectGesturesGtk, shiftClickInsideTheFrameAddsWhatIsNotSelected) {
    open(TOOL_SMART_SELECT, 1.0);
    reset();
    const Stroke* between = addStroke(250);
    named[between] = "d";
    control->getUndoRedoHandler()->clearContents();
    const P onB{150, 200}, onC{150, 300}, onD{150, 250};

    click(onB);
    state = GDK_SHIFT_MASK;
    click(onC);
    ASSERT_EQ(selected(), "bc2");
    EXPECT_LE(xournal->getSelection()->getSnappedBounds().y, 200);
    EXPECT_GE(xournal->getSelection()->getSnappedBounds().y + xournal->getSelection()->getSnappedBounds().height, 300);

    // On a selected object nothing changes, even when the pointer is not quite still
    press(onC);
    move({onC.x + 2, onC.y});
    release({onC.x + 2, onC.y});
    click(onC);
    EXPECT_EQ(selected(), "bc2");

    // Between the selected ones there is d: the frame does not take the click away from it
    press(onD);
    move({onD.x + 3, onD.y + 1});
    release({onD.x + 3, onD.y + 1});
    EXPECT_EQ(selected(), "bcd2");
    EXPECT_DOUBLE_EQ(between->getPoint(0).x, 60) << "the wobble of the click has moved something";

    // In the frame but on nothing: all stays
    click({150, 275});
    EXPECT_EQ(selected(), "bcd2");
}

/// A drag with Shift on the selection still moves it
TEST_F(SelectGesturesGtk, shiftDragOnTheSelectionMovesIt) {
    open(TOOL_SMART_SELECT, 1.0);
    reset();
    click({150, 200});
    state = GDK_SHIFT_MASK;
    press({150, 200});
    move({150, 260});
    release({150, 260});
    EXPECT_EQ(selected(), "b2");
    EXPECT_EQ(control->getUndoRedoHandler()->undoDescription(), "Undo: Move");
}

/// A selected object on top of another one: Shift+click on it does not pick what is hidden below
TEST_F(SelectGesturesGtk, shiftClickOnASelectedObjectDoesNotReachThroughIt) {
    open(TOOL_SMART_SELECT, 1.0);
    reset();
    named[addStroke(400)] = "below";
    named[addStroke(400)] = "above";
    click({150, 400});
    ASSERT_EQ(selected(), "above2");
    state = GDK_SHIFT_MASK;
    click({150, 400});
    EXPECT_EQ(selected(), "above2");
}

}  // namespace

/// A pen which rests sends events with the same place and another pressure. If the object is out of view, the page must
/// not scroll to it and take it along: that is for a drag
TEST_F(SelectGesturesGtk, aRestingPenDoesNotPanAndMove) {
    open(TOOL_SMART_SELECT, 1.0);  // Scrolls to the second page
    control->getSettings()->setEdgePanSpeed(20);
    reset();
    deviceClass = INPUT_DEVICE_PEN;
    GtkAdjustment* scroll = xournal->getScrollHandling()->getVertical();
    const double before = gtk_adjustment_get_value(scroll);
    // Longer than the interval of the timer which pans
    auto rest = [] {
        bool over = false;
        g_timeout_add_once(100, [](gpointer d) { *static_cast<bool*>(d) = true; }, &over);
        while (!over) {
            g_main_context_iteration(nullptr, true);
        }
    };

    press(B);
    ASSERT_EQ(selected(), "b2");
    ASSERT_LT(view->getPixelPosition().y + B.y + 20, before) << "the object is above what is visible";
    move(B);
    rest();
    EXPECT_EQ(gtk_adjustment_get_value(scroll), before);
    release(B);
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());

    press(B);
    move({B.x + 20, B.y});
    rest();
    EXPECT_LT(gtk_adjustment_get_value(scroll), before) << "a drag pans";
    release({B.x + 20, B.y});
    EXPECT_EQ(control->getUndoRedoHandler()->undoDescription(), "Undo: Move");
}
