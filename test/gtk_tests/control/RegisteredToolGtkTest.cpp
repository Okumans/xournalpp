/*
 * Xournal++
 *
 * A tool which only this file knows: registered at run time, it is selected, gets the events of a gesture, draws a
 * preview and commits one undo step, with nothing about it in the page view or the input handlers.
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>
#include <vector>

#include "../PageViewTestPeer.h"
#include "control/ToolHandler.h"
#include "control/canvastool/CanvasTool.h"
#include "control/canvastool/CanvasToolRegistry.h"
#include "control/tools/StrokeHandler.h"
#include "control/toolstyle/ToolController.h"  // for ToolController
#include "gui/inputdevices/InputContext.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/widgets/XournalWidget.h"
#include "undo/UndoRedoHandler.h"
#include "util/raii/CairoWrappers.h"

#include "DocumentEdit.h"
#include "StampTool.h"
#include "ToolFixture.h"
#include "WaitFor.h"

namespace {
using xoj::test::Log;
using xoj::test::STAMP_ID;
using xoj::test::StampTool;
using xoj::test::waitFor;

class RegisteredToolGtk: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
        auto added = control->getToolHandler()->getToolRegistry().add(std::make_unique<StampTool>(log));
        ASSERT_TRUE(added);
        stamp = std::move(*added);
    }
    void TearDown() override { tearDown(); }

    void choose() {
        ASSERT_TRUE(control->getToolController().selectTool(STAMP_ID));
        pump();
    }

    /// Whether the pixel of the page view at (x, y) is the red of the preview
    bool isRedAt(int x, int y) {
        xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 400, 400),
                                            xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
        GdkRectangle area{0, 0, 400, 400};
        view->paintPage(cr.get(), &area);
        cairo_surface_flush(surface.get());
        const auto* row =
                cairo_image_surface_get_data(surface.get()) + y * cairo_image_surface_get_stride(surface.get());
        return reinterpret_cast<const uint32_t*>(row)[x] == 0xffff0000U;
    }

    /// The overlays are painted only over a rendered page
    void waitForPage() {
        view->rerenderPage();
        ASSERT_TRUE(waitFor([this] { return PageViewTestPeer::isRendered(view); }, 10));
    }

    Log log;
    xoj::util::Registration stamp;  ///< The tool goes with it
};

TEST_F(RegisteredToolGtk, isSelectedById) {
    choose();
    auto* tools = control->getToolHandler();
    EXPECT_EQ(tools->activeCanvasTool().id(), STAMP_ID);
    EXPECT_EQ(tools->getToolType(), TOOL_NONE);
    EXPECT_FALSE(control->getToolController().selectTool("test.unknown"));
    EXPECT_EQ(tools->activeCanvasTool().id(), STAMP_ID);
    ASSERT_TRUE(control->getToolController().selectTool("xournalpp.pen"));
    EXPECT_EQ(tools->getToolType(), TOOL_PEN);
}

/// A tool which draws strokes as the pen does
class InkTool: public xoj::canvastool::CanvasTool {
public:
    explicit InkTool(const char* id): CanvasTool(id, spec_()) {}
    std::optional<StrokeTool> strokeTool() const override { return StrokeTool::PEN; }
    std::unique_ptr<InputHandler> createGesture(const xoj::canvastool::GestureContext& c) const override {
        return std::make_unique<StrokeHandler>(&c.control, c.page, c.view.getStraightLineConstraint(),
                                               c.view.getShapeRecognizer());
    }

private:
    static xoj::tool::ToolSpec spec_() {
        xoj::tool::ToolSpec spec;
        spec.displayName = "Ink";
        spec.requiresClearedSelection = true;
        spec.capabilities = TOOL_CAP_COLOR | TOOL_CAP_SIZE;
        return spec;
    }
};

TEST_F(RegisteredToolGtk, aShiftClickConnectsOnlyToALineOfTheSameTool) {
    auto& registry = control->getToolHandler()->getToolRegistry();
    auto first = registry.add(std::make_unique<InkTool>("test.ink"));
    auto second = registry.add(std::make_unique<InkTool>("test.other-ink"));
    ASSERT_TRUE(first && second);
    auto lastStroke = [&] {
        const auto all = page->getSelectedLayer()->getElementsView();
        return static_cast<const Stroke*>(*all.rbegin());
    };
    auto shiftClick = [&](double x, double y) {
        view->onButtonPressEvent(pos(x, y, GDK_SHIFT_MASK));
        view->onButtonReleaseEvent(pos(x, y, GDK_SHIFT_MASK));
    };

    ASSERT_TRUE(control->getToolController().selectTool("test.ink"));
    view->onButtonPressEvent(pos(100, 100));
    view->onMotionNotifyEvent(pos(200, 100));
    view->onButtonReleaseEvent(pos(200, 100));

    ASSERT_TRUE(control->getToolController().selectTool("test.other-ink"));
    shiftClick(300, 150);
    EXPECT_NEAR(lastStroke()->getPoint(0).x, 300, 1) << "a line of its own, not one from the other tool's end";

    shiftClick(300, 250);
    EXPECT_NEAR(lastStroke()->getPoint(0).y, 150, 1) << "its own end is continued";
}

TEST_F(RegisteredToolGtk, anIdIsTakenOnce) {
    EXPECT_FALSE(control->getToolHandler()->getToolRegistry().add(std::make_unique<StampTool>(log)));
}

TEST_F(RegisteredToolGtk, pressMoveAndReleaseDrawAPreviewAndMakeOneUndoStep) {
    choose();
    waitForPage();
    const size_t before = elementCount();

    view->onButtonPressEvent(pos(100, 100));
    view->onMotionNotifyEvent(pos(200, 160));
    EXPECT_TRUE(isRedAt(150, 130));
    EXPECT_EQ(elementCount(), before) << "a preview is not in the page";
    view->onButtonReleaseEvent(pos(200, 160));

    EXPECT_EQ(log, (Log{"press", "move", "release"}));
    EXPECT_FALSE(isRedAt(150, 130));
    EXPECT_EQ(elementCount(), before + 1);
    control->getUndoRedoHandler()->undo();
    EXPECT_EQ(elementCount(), before);
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
}

/// As a tool of a plugin will: the preview is a Drawing
TEST_F(RegisteredToolGtk, aDrawingAsPreviewComesAndGoesWithTheGesture) {
    constexpr const char* ID = "test.drawing-stamp";
    auto added = control->getToolHandler()->getToolRegistry().add(std::make_unique<StampTool>(
            log, ID, "Drawing stamp", InputHandler::Persistence::NONE, xoj::test::StampPreview::DRAWING));
    ASSERT_TRUE(added);
    const auto drawingStamp = std::move(*added);
    ASSERT_TRUE(control->getToolController().selectTool(ID));
    pump();
    waitForPage();
    const size_t before = elementCount();

    view->onButtonPressEvent(pos(100, 100));
    view->onMotionNotifyEvent(pos(200, 160));
    EXPECT_TRUE(isRedAt(150, 130));
    view->onMotionNotifyEvent(pos(130, 120));
    EXPECT_FALSE(isRedAt(150, 130)) << "replaced by a smaller one";
    EXPECT_TRUE(isRedAt(115, 110));
    view->onButtonReleaseEvent(pos(130, 120));
    EXPECT_FALSE(isRedAt(115, 110));
    EXPECT_EQ(elementCount(), before + 1);

    view->onButtonPressEvent(pos(100, 100));
    view->onMotionNotifyEvent(pos(200, 160));
    view->onSequenceCancelEvent(device);
    EXPECT_FALSE(isRedAt(150, 130));

    view->onButtonPressEvent(pos(100, 100));
    view->onMotionNotifyEvent(pos(200, 160));
    ASSERT_TRUE(control->getToolController().selectTool("xournalpp.pen"));
    EXPECT_FALSE(isRedAt(150, 130)) << "gone with the gesture";
}

TEST_F(RegisteredToolGtk, aCancelledSequenceLeavesNothing) {
    choose();
    waitForPage();
    const size_t before = elementCount();

    view->onButtonPressEvent(pos(100, 100));
    view->onMotionNotifyEvent(pos(200, 160));
    view->onSequenceCancelEvent(device);

    EXPECT_EQ(log, (Log{"press", "move", "cancel"}));
    EXPECT_FALSE(isRedAt(150, 130));
    EXPECT_EQ(elementCount(), before);
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
}

TEST_F(RegisteredToolGtk, choosingAnotherToolEndsItsGesture) {
    choose();
    view->onButtonPressEvent(pos(100, 100));
    ASSERT_TRUE(control->getToolController().selectTool("xournalpp.pen"));
    EXPECT_EQ(log, (Log{"press", "cancel"}));
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
}

/// A mouse press on the canvas reaches it the same way as it reaches the application's tools
TEST_F(RegisteredToolGtk, aPressOnTheCanvasStartsItsGesture) {
    choose();
    auto* input = GTK_XOURNAL(xournal->getWidget())->input;
    const auto origin = view->getPixelPosition();
    InputEvent e{};
    e.type = BUTTON_PRESS_EVENT;
    e.device = gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(xournal->getWidget())));
    e.deviceId = device;
    e.timestamp = 100;
    e.relative = {origin.x + 100.0, origin.y + 100.0};
    e.absolute = e.relative;
    e.button = 1;
    e.deviceName = "test device";
    e.deviceClass = INPUT_DEVICE_MOUSE;
    input->dispatchMouseEventForTest(e);
    e.type = BUTTON_RELEASE_EVENT;
    e.timestamp = 200;
    input->dispatchMouseEventForTest(e);
    EXPECT_EQ(log, (Log{"press", "release"}));
}

}  // namespace
