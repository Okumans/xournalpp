/*
 * Xournal++
 *
 * The five tools which select with one press or drag (box and lasso, on one layer or all; select object), followed from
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
#include "gui/widgets/XournalWidget.h"
#include "model/DocumentWrite.h"
#include "undo/UndoRedoHandler.h"
#include "util/Color.h"
#include "util/raii/CairoWrappers.h"

#include "ToolFixture.h"
#include "WaitFor.h"

namespace {

constexpr std::array<ToolType, 5> TOOLS{TOOL_SELECT_RECT, TOOL_SELECT_REGION, TOOL_SELECT_MULTILAYER_RECT,
                                        TOOL_SELECT_MULTILAYER_REGION, TOOL_SELECT_OBJECT};

struct P {
    double x;
    double y;
};

class SelectGesturesGtk: public ::testing::Test, public ToolFixture {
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

    /// A window with two empty pages
    void open(ToolType type, double zoom) {
        setUp();
        control->getPageBackgroundChangeController()->insertNewPage(1, false);
        control->firePageSelected(page);
        control->getZoomControl()->setZoom(zoom);
        pump();
        tool = type;
    }

    /// The three strokes, and everything else as at the start
    void reset() {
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
        named[addStroke(100)] = "a";
        edit([&](const DocumentWrite& write) {
            page->addLayer(write, new Layer());
            page->setSelectedLayerId(write, 2);
        });
        named[addStroke(200)] = "b";
        named[addStroke(300)] = "c";
        control->getUndoRedoHandler()->clearContents();
        choose(tool);
    }

    bool isBox() const { return tool == TOOL_SELECT_RECT || tool == TOOL_SELECT_MULTILAYER_RECT; }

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

    /// What there is when the case is over, and whether the pen draws one stroke then
    std::string finish() {
        std::string out = selected();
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
};

constexpr P B{150, 200};                ///< on the stroke "b"
constexpr P NOTHING{400, 450};          ///< on no element
constexpr P B1{40, 170}, B2{230, 230};  ///< around "b"
constexpr P C1{40, 270}, C2{230, 330};  ///< around "c"


class SelectGesturesTable: public SelectGesturesGtk, public ::testing::WithParamInterface<std::tuple<size_t, double>> {
protected:
    void addShift() { state = GDK_SHIFT_MASK; }
    void noShift() { state = GdkModifierType(0); }

    void setButtons(bool buttonIsTip, bool buttonHasTheTool) {
        deviceClass = INPUT_DEVICE_PEN;
        control->getSettings()->setInputSystemTPCButtonEnabled(buttonIsTip);
        *control->getSettings()->getButtonConfig(BUTTON_STYLUS_ONE) =
                ButtonConfig(buttonHasTheTool ? tool : TOOL_NONE, std::nullopt, TOOL_SIZE_NONE,
                             DRAWING_TYPE_DONT_CHANGE, ERASER_TYPE_NONE);
        control->getToolHandler()->loadButtonSettings();
    }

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

    /// Something to record in the middle of a case
    void note() { notes += PageViewTestPeer::gesture(view, control.get()) + "/" + selected() + " "; }

    std::string notes;
};

/// Set XOPP_RECORD to print the results instead of comparing them
TEST_P(SelectGesturesTable, whatIsSelected) {
    struct Row {
        const char* name;
        std::function<void()> run;
        /// In the order of TOOLS
        std::array<const char*, 5> expected;
    };
    const std::vector<Row> rows{
#include "SelectGesturesTable.inc"
    };
    const auto [toolIndex, zoom] = GetParam();
    const bool record = std::getenv("XOPP_RECORD") != nullptr;
    open(TOOLS[toolIndex], zoom);
    for (const Row& row: rows) {
        SCOPED_TRACE(row.name);
        notes.clear();
        reset();
        row.run();
        const std::string actual = notes + finish();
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

}  // namespace
