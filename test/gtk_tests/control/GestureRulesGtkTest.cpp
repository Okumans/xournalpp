/*
 * Xournal++
 *
 * What the canvas does for the gesture of any tool, shown with a tool which only this file knows: it can be finished
 * before the release, choose another tool from inside an event, forget its preview, and select.
 *
 * @license GNU GPLv2 or later
 */

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../PageViewTestPeer.h"
#include "control/ToolHandler.h"
#include "control/canvastool/CanvasTool.h"
#include "control/canvastool/CanvasToolRegistry.h"
#include "control/toolstyle/ToolController.h"
#include "gui/inputdevices/InputContext.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/widgets/XournalWidget.h"
#include "model/DocumentWrite.h"
#include "model/Text.h"
#include "view/overlays/OverlayView.h"

#include "ToolFixture.h"

namespace {

/// What the gesture of the test does in its events, by their names
struct Script {
    std::vector<std::string> log;
    std::function<void(const std::string&)> inside = [](const std::string&) {};
    std::string finishedAfter;  ///< the event after which it has done its work
};

/// Draws nothing, and nobody but the canvas removes it
class ForgottenView: public xoj::view::OverlayView {
public:
    ForgottenView(xoj::view::Repaintable* parent, const OverlayBase* gesture): OverlayView(parent), gesture(gesture) {}
    void draw(cairo_t*) const override {}
    bool isViewOf(const OverlayBase* o) const override { return o == gesture; }
    Range getOverlayBounds() const override { return {}; }

private:
    const OverlayBase* gesture;
};

class ScriptedGesture: public InputHandler {
public:
    ScriptedGesture(Control* control, const PageRef& page, Script& script):
            InputHandler(control, page), script(script) {}
    ~ScriptedGesture() override { script.log.emplace_back("gone"); }

    void onButtonPressEvent(const PositionInputData&, double) override { event("press"); }
    bool onMotionNotifyEvent(const PositionInputData&, double) override {
        event("move");
        return true;
    }
    void onButtonReleaseEvent(const PositionInputData&, double) override { event("release"); }
    void onButtonDoublePressEvent(const PositionInputData&, double) override { event("double"); }
    void onSequenceCancelEvent() override { script.log.emplace_back("cancel"); }
    bool isFinished() const override { return finished; }
    std::unique_ptr<xoj::view::OverlayView> createView(xoj::view::Repaintable* parent) const override {
        return std::make_unique<ForgottenView>(parent, this);
    }

private:
    void event(const std::string& name) {
        script.log.emplace_back(name);
        script.inside(name);
        // Reads the gesture: it must still be there
        finished = script.finishedAfter == name;
        script.log.back() += finished ? "!" : "";
    }
    Script& script;
    bool finished = false;
};

constexpr const char* ID = "test.scripted";

class ScriptedTool: public xoj::canvastool::CanvasTool {
public:
    ScriptedTool(Script& script, bool selects): CanvasTool(ID, spec_(selects)), script(script) {}
    std::unique_ptr<InputHandler> createGesture(const xoj::canvastool::GestureContext& c) const override {
        return std::make_unique<ScriptedGesture>(&c.control, c.page, script);
    }

private:
    static xoj::tool::ToolSpec spec_(bool selects) {
        xoj::tool::ToolSpec spec;
        spec.displayName = "Scripted";
        spec.isSelect = selects;
        spec.isSelectSingleLayer = selects;
        return spec;
    }
    Script& script;
};

class GestureRulesGtk: public ::testing::Test, public ToolFixture {
protected:
    using Log = std::vector<std::string>;

    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
    }
    void TearDown() override {
        if (control) {
            tearDown();
        }
    }

    void useScriptedTool(bool selects = false) {
        auto added = control->getToolHandler()->getToolRegistry().add(std::make_unique<ScriptedTool>(script, selects));
        ASSERT_TRUE(added);
        registration = std::move(*added);
        ASSERT_TRUE(control->getToolController().selectTool(ID));
        pump();
    }

    void press(double x, double y) { view->onButtonPressEvent(pos(x, y)); }
    void move(double x, double y) { view->onMotionNotifyEvent(pos(x, y)); }
    void release(double x, double y) { view->onButtonReleaseEvent(pos(x, y)); }

    /// As the mouse sends it
    void mouse(InputEventType type, double x, double y, GdkModifierType state = GdkModifierType(0)) {
        const auto origin = view->getPixelPosition();
        InputEvent e{};
        e.type = type;
        e.device = gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(xournal->getWidget())));
        e.deviceId = device;
        e.timestamp = time += 50;
        e.relative = {origin.x + x, origin.y + y};
        e.absolute = e.relative;
        e.button = type == MOTION_EVENT ? 0 : 1;
        e.state = state;
        e.deviceName = "test device";
        e.deviceClass = INPUT_DEVICE_MOUSE;
        GTK_XOURNAL(xournal->getWidget())->input->dispatchMouseEventForTest(e);
        pump();
    }

    void expectThePenDraws() {
        choose(TOOL_PEN);
        const size_t before = elementCount();
        press(100, 500);
        move(200, 540);
        release(200, 540);
        EXPECT_EQ(elementCount(), before + 1);
    }

    Script script;
    xoj::util::Registration registration;
    guint32 time = 1000;
};

TEST_F(GestureRulesGtk, aGestureWhichIsFinishedAtThePressGetsNothingMore) {
    useScriptedTool();
    script.finishedAfter = "press";
    press(100, 100);
    EXPECT_EQ(script.log, (Log{"press!", "gone"}));
    EXPECT_FALSE(view->hasOverlayViews());
    move(150, 100);
    release(150, 100);
    EXPECT_EQ(script.log, (Log{"press!", "gone"}));
    press(100, 100);
    EXPECT_EQ(script.log.size(), 4U) << "the next press starts a new one";
    release(100, 100);
    expectThePenDraws();
}

TEST_F(GestureRulesGtk, aGestureCanBeFinishedInTheMiddleOfADrag) {
    useScriptedTool();
    script.finishedAfter = "move";
    press(100, 100);
    EXPECT_TRUE(view->hasOverlayViews());
    move(150, 100);
    EXPECT_EQ(script.log, (Log{"press", "move!", "gone"}));
    EXPECT_FALSE(view->hasOverlayViews());
    // The button is still down: another device cannot start in between
    move(160, 100);
    release(160, 100);
    EXPECT_EQ(script.log.size(), 3U);
    expectThePenDraws();
}

TEST_F(GestureRulesGtk, aGestureCanChooseAnotherToolFromInside) {
    for (const std::string where: {"press", "move", "release", "double"}) {
        SCOPED_TRACE(where);
        script = {};
        useScriptedTool();
        script.inside = [&](const std::string& event) {
            if (event == where) {
                control->getToolController().selectTool("xournalpp.eraser");
                script.log.emplace_back("inside");
            }
        };
        press(100, 100);
        view->onButtonDoublePressEvent(pos(100, 100));
        move(150, 100);
        release(150, 100);
        // Cancelled, but not deleted before its own call has returned
        ASSERT_GE(script.log.size(), 4U);
        EXPECT_EQ(Log(script.log.end() - 4, script.log.end()), (Log{where, "cancel", "inside", "gone"}));
        EXPECT_FALSE(view->hasOverlayViews());
        EXPECT_EQ(PageViewTestPeer::gesture(view, control.get()), "");
        expectThePenDraws();
        registration = {};
    }
}

TEST_F(GestureRulesGtk, thePreviewGoesWithTheGestureEvenIfItForgets) {
    useScriptedTool();
    press(100, 100);
    ASSERT_TRUE(view->hasOverlayViews());
    release(100, 100);
    EXPECT_FALSE(view->hasOverlayViews());
    press(100, 100);
    ASSERT_TRUE(view->hasOverlayViews());
    view->onSequenceCancelEvent(device);
    EXPECT_FALSE(view->hasOverlayViews());
}

TEST_F(GestureRulesGtk, aRunningGestureGetsTheDoublePress) {
    useScriptedTool();
    press(100, 100);
    view->onButtonDoublePressEvent(pos(100, 100));
    release(100, 100);
    EXPECT_EQ(script.log, (Log{"press", "double", "release", "gone"}));
}

/// An added tool says in its ToolSpec that it selects. What follows from that is the same as for a box.
TEST_F(GestureRulesGtk, anAddedSelectToolKeepsTheSelectionWithShift) {
    Stroke* stroke = addStroke(200);
    useScriptedTool(true);
    auto select = [&] {
        xournal->setSelection(
                SelectionFactory::createFromElementOnActiveLayer(control.get(), page, view, stroke).release());
        pump();
    };
    select();
    const Tool& tool = *control->getToolHandler()->getActiveTool();
    EXPECT_TRUE(tool.hasCapability(TOOL_CAP_COLOR)) << "the style of the selected stroke can be changed";

    // With Shift the press is the tool's, also over the selection
    mouse(BUTTON_PRESS_EVENT, 130, 200, GDK_SHIFT_MASK);
    mouse(MOTION_EVENT, 160, 230, GDK_SHIFT_MASK);
    mouse(MOTION_EVENT, 170, 240);  // Shift is let go on the way
    mouse(BUTTON_RELEASE_EVENT, 170, 240);
    EXPECT_EQ(script.log, (Log{"press", "move", "move", "release", "gone"}));
    EXPECT_NE(xournal->getSelection(), nullptr);

    // Without it, a press on the selection moves it, and a press elsewhere ends it first
    script.log.clear();
    mouse(BUTTON_PRESS_EVENT, 130, 200);
    mouse(BUTTON_RELEASE_EVENT, 130, 200);
    EXPECT_EQ(script.log, Log{});
    EXPECT_NE(xournal->getSelection(), nullptr);
    mouse(BUTTON_PRESS_EVENT, 400, 500);
    EXPECT_EQ(xournal->getSelection(), nullptr);
    EXPECT_FALSE(tool.hasCapability(TOOL_CAP_COLOR));
    mouse(BUTTON_RELEASE_EVENT, 400, 500);
    EXPECT_EQ(script.log, (Log{"press", "release", "gone"}));
}

class DoubleClickWithSelectTool: public GestureRulesGtk, public ::testing::WithParamInterface<ToolType> {};

/// Nothing is selected by the first click, so the second press starts a box or a lasso, or selects. The text opens, and
/// what the press started is over.
TEST_P(DoubleClickWithSelectTool, opensTheText) {
    auto text = std::make_unique<Text>();
    text->setText("some words");
    text->move(100, 300);
    const auto box = text->getBoundingBox();
    edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(text)); });
    page->firePageChanged();
    choose(GetParam());

    const auto at = pos(box.x + box.width / 2, box.y + box.height / 2);
    view->onButtonPressEvent(at);
    view->onButtonDoublePressEvent(at);
    EXPECT_NE(view->getTextEditor(), nullptr);
    view->onButtonReleaseEvent(at);
    EXPECT_EQ(PageViewTestPeer::gesture(view, control.get()), "text");
    EXPECT_EQ(xournal->getSelection(), nullptr);
    expectThePenDraws();
}

INSTANTIATE_TEST_SUITE_P(Tools, DoubleClickWithSelectTool,
                         ::testing::Values(TOOL_SELECT_RECT, TOOL_SELECT_REGION, TOOL_SELECT_MULTILAYER_RECT,
                                           TOOL_SELECT_MULTILAYER_REGION, TOOL_SELECT_OBJECT),
                         [](const auto& info) { return std::string(toolTypeToString(info.param)); });

/// "Try to select" for strokes which the filter takes as a tap: Shift adds, also if there is nothing to add to
TEST_F(GestureRulesGtk, aTapWithShiftSelectsWithoutASelection) {
    addStroke(200);
    choose(TOOL_PEN);
    control->getSettings()->setTrySelectOnStrokeFiltered(true);
    view->onTapEvent(pos(130, 200, GDK_SHIFT_MASK));
    ASSERT_NE(xournal->getSelection(), nullptr);
    EXPECT_EQ(xournal->getSelection()->getElementsView().size(), 1U);
}

}  // namespace
