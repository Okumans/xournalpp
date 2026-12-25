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

#include "../DocumentEdit.h"
#include "../PageViewTestPeer.h"
#include "control/ToolHandler.h"
#include "control/canvastool/CanvasTool.h"
#include "control/canvastool/CanvasToolRegistry.h"
#include "control/tools/InputHandler.h"
#include "gui/inputdevices/InputContext.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/widgets/XournalWidget.h"
#include "model/PageRef.h"
#include "model/Point.h"
#include "undo/InsertUndoAction.h"
#include "undo/UndoRedoHandler.h"
#include "util/DispatchPool.h"
#include "util/Range.h"
#include "util/raii/CairoWrappers.h"
#include "view/Repaintable.h"
#include "view/overlays/OverlayView.h"

#include "ToolFixture.h"

namespace {

/// What the tool saw
using Log = std::vector<std::string>;

class StampHandler;

/// A red box from the press to the pointer
class StampView: public xoj::view::OverlayView, public xoj::util::Listener<StampView> {
public:
    StampView(const StampHandler& handler, xoj::view::Repaintable* parent);
    ~StampView() noexcept override { unregisterFromPool(); }
    void draw(cairo_t* cr) const override;
    bool isViewOf(const OverlayBase* overlay) const override;

    void on(const Range& damaged) { parent->flagDirtyRegion(damaged); }
    void deleteOn(const Range& damaged) { parent->deleteOverlayView(this, damaged); }  // deletes *this

private:
    const StampHandler& handler;
};

class StampHandler: public InputHandler {
public:
    StampHandler(Control* control, const PageRef& page, Log& log): InputHandler(control, page), log(log) {}

    void onButtonPressEvent(const PositionInputData& pos, double zoom) override {
        log.emplace_back("press");
        start = end = Point(pos.x / zoom, pos.y / zoom);
    }
    bool onMotionNotifyEvent(const PositionInputData& pos, double zoom) override {
        log.emplace_back("move");
        end = Point(pos.x / zoom, pos.y / zoom);
        pool->dispatch(box());
        return true;
    }
    void onButtonReleaseEvent(const PositionInputData&, double) override {
        log.emplace_back("release");
        auto s = std::make_unique<Stroke>();
        s->setWidth(2);
        s->addPoint(start);
        s->addPoint(end);
        Layer* layer = page->getSelectedLayer();
        control->getUndoRedoHandler()->addUndoAction(std::make_unique<InsertUndoAction>(page, layer, s.get()));
        xoj::test::editDocument(*control, [&] { layer->addElement(std::move(s)); });
        page->firePageChanged();
        pool->dispatchAndClear(box());
    }
    void onSequenceCancelEvent() override {
        log.emplace_back("cancel");
        pool->dispatchAndClear(box());
    }
    void onButtonDoublePressEvent(const PositionInputData&, double) override {}
    bool onKeyPressEvent(const KeyEvent&) override { return false; }
    bool onKeyReleaseEvent(const KeyEvent&) override { return false; }

    std::unique_ptr<xoj::view::OverlayView> createView(xoj::view::Repaintable* parent) const override {
        return std::make_unique<StampView>(*this, parent);
    }

    Range box() const {
        Range r(start.x, start.y);
        r.addPoint(end.x, end.y);
        return r;
    }

    std::shared_ptr<xoj::util::DispatchPool<StampView>> pool = std::make_shared<xoj::util::DispatchPool<StampView>>();

private:
    Log& log;
    Point start;
    Point end;
};

StampView::StampView(const StampHandler& handler, xoj::view::Repaintable* parent):
        OverlayView(parent), handler(handler) {
    registerToPool(handler.pool);
}

void StampView::draw(cairo_t* cr) const {
    xoj::util::CairoSaveGuard saveGuard(cr);
    const Range r = handler.box();
    cairo_set_source_rgb(cr, 1, 0, 0);
    cairo_rectangle(cr, r.minX, r.minY, r.getWidth(), r.getHeight());
    cairo_fill(cr);
}

bool StampView::isViewOf(const OverlayBase* overlay) const { return overlay == &handler; }

constexpr const char* STAMP_ID = "test.stamp";

class StampTool: public xoj::canvastool::CanvasTool {
public:
    explicit StampTool(Log& log): CanvasTool(STAMP_ID, spec_()), log(log) {}

    std::unique_ptr<InputHandler> createGesture(const xoj::canvastool::GestureContext& c) const override {
        return std::make_unique<StampHandler>(&c.control, c.page, log);
    }

private:
    static xoj::tool::ToolSpec spec_() {
        xoj::tool::ToolSpec spec;
        spec.displayName = "Stamp";
        spec.requiresClearedSelection = true;
        return spec;
    }
    Log& log;
};

class RegisteredToolGtk: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
        ASSERT_NE(control->getToolHandler()->getToolRegistry().add(std::make_unique<StampTool>(log)), nullptr);
    }
    void TearDown() override { tearDown(); }

    void choose() {
        ASSERT_TRUE(control->selectTool(STAMP_ID));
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
        const gint64 limit = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
        view->rerenderPage();
        while (!PageViewTestPeer::isRendered(view) && g_get_monotonic_time() < limit) {
            pump();
        }
        ASSERT_TRUE(PageViewTestPeer::isRendered(view));
    }

    Log log;
};

TEST_F(RegisteredToolGtk, isSelectedById) {
    choose();
    auto* tools = control->getToolHandler();
    EXPECT_EQ(tools->activeCanvasTool().id(), STAMP_ID);
    EXPECT_EQ(tools->getToolType(), TOOL_NONE);
    EXPECT_FALSE(control->selectTool("test.unknown"));
    EXPECT_EQ(tools->activeCanvasTool().id(), STAMP_ID);
    ASSERT_TRUE(control->selectTool("xournalpp.pen"));
    EXPECT_EQ(tools->getToolType(), TOOL_PEN);
}

TEST_F(RegisteredToolGtk, anIdIsTakenOnce) {
    EXPECT_EQ(control->getToolHandler()->getToolRegistry().add(std::make_unique<StampTool>(log)), nullptr);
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
    ASSERT_TRUE(control->selectTool("xournalpp.pen"));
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
