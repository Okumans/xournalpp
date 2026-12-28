#include <cmath>
#include <iostream>
#include <memory>
#include <mutex>
#include <numbers>
#include <utility>
#include <vector>

#include <adwaita.h>
#include <cairo-pdf.h>
#include <config-test.h>
#include <glib/gstdio.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../SelectNew.h"
#include "control/Control.h"
#include "control/ScrollHandler.h"
#include "control/ToolHandler.h"
#include "control/UndoRedoController.h"
#include "control/actions/ActionDatabase.h"
#include "control/files/DocumentOpener.h"
#include "control/jobs/XournalScheduler.h"
#include "control/layer/LayerController.h"
#include "control/settings/Settings.h"
#include "control/stylebar/StyleBarController.h"
#include "control/stylebar/StyleBarModel.h"
#include "control/tools/EditSelection.h"
#include "control/tools/PdfElemSelection.h"
#include "control/tools/ShapeToolHandler.h"
#include "control/tools/StrokeHandler.h"
#include "control/tools/TextEditor.h"
#include "control/toolstyle/ToolController.h"  // for ToolController
#include "control/zoom/ZoomControl.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/PdfFloatingToolbox.h"
#include "gui/XournalView.h"
#include "gui/XournalppCursor.h"
#include "gui/inputdevices/BareKeyShortcuts.h"
#include "gui/inputdevices/MouseInputHandler.h"
#include "gui/inputdevices/PositionInputData.h"
#include "gui/scroll/ScrollHandling.h"
#include "gui/stylebar/StyleBar.h"
#include "gui/toolbarMenubar/model/ColorPalette.h"
#include "gui/widgets/XournalWidget.h"
#include "model/Document.h"
#include "model/Shape.h"
#include "model/ShapeBinding.h"
#include "model/Stroke.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "undo/UndoRedoHandler.h"

#include "DocumentEdit.h"
#include "WaitFor.h"

namespace {

class InjectedMouse: public MouseInputHandler {
public:
    using MouseInputHandler::MouseInputHandler;
    void press(InputEvent event) {
        deviceClassPressed = true;
        actionStart(event);
    }
    void move(InputEvent event) { actionMotion(event); }
    void release(InputEvent event) {
        deviceClassPressed = false;
        actionEnd(event);
    }
};

class DrawingInteractionTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.DrawingInteractionTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        GError* regErr = nullptr;
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, &regErr))
                << (regErr ? regErr->message : "unknown error");
        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        control->getSettings()->setAutosaveEnabled(false);
        control->getSettings()->setDrawDirModsEnabled(false);
        control->getSettings()->setSnapGrid(false);
        control->getSettings()->setSnapRotation(false);
        control->getSettings()->setStrokeFilterEnabled(false);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        page = control->getCurrentPage();
        ASSERT_TRUE(page);
        control->getToolController().selectTool(TOOL_PEN);
        window->show(nullptr);
        while (g_main_context_iteration(nullptr, false)) {}
        control->getZoomControl()->setZoomFitMode(false);
        control->getZoomControl()->setZoom(1.0);
        control->getScheduler()->start();
    }

    void TearDown() override {
        if (control) {
            control->clearSelection();
            control->getScheduler()->stop();
            while (g_main_context_iteration(nullptr, false)) {}
        }
        // Keep Control alive while the window's views unregister their listeners.
        window.reset();
        while (g_main_context_iteration(nullptr, false)) {}
        control.reset();
        if (app) {
            g_object_unref(app);
            app = nullptr;
        }
        while (g_main_context_iteration(nullptr, false)) {}
    }

    PositionInputData pos(double x, double y, GdkModifierType state = GdkModifierType(0)) {
        PositionInputData p{};
        p.x = x;
        p.y = y;
        p.pressure = Point::NO_PRESSURE;
        p.state = state;
        return p;
    }

    KeyEvent key(guint keyval, GdkModifierType state = GdkModifierType(0)) { return {keyval, state, nullptr}; }

    ShapeToolHandler shapeTool(ShapeToolKind kind) {
        control->getToolController().selectTool(TOOL_SHAPE);
        control->getToolHandler()->setShapeKind(kind);
        return ShapeToolHandler(control.get(), page);
    }

    static const xoj::shape::Frame& frame(const ShapeToolHandler& h) { return h.getPreview()->getFrame(); }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
    PageRef page;
};

TEST_F(DrawingInteractionTest, selectionCursorTracksHoverPressAndReleaseAcrossTools) {
    auto* view = window->getXournal();
    auto* pageView = view->getViewFor(0);
    auto* cursor = view->getCursor();
    auto* display = gtk_widget_get_display(view->getWidget());
    auto* pointer = gdk_seat_get_pointer(gdk_display_get_default_seat(display));
    InjectedMouse mouse(GTK_XOURNAL(view->getWidget())->input);
    const auto pagePosition = pageView->getPixelPosition();
    InputEvent event;
    event.device = pointer;
    event.deviceClass = INPUT_DEVICE_MOUSE;
    event.deviceId = DeviceId(pointer);
    event.button = 1;
    event.timestamp = 1000;
    event.absolute = {130, 130};
    event.relative = {double(pagePosition.x + 130), double(pagePosition.y + 130)};
    auto expectCursor = [&](const char* name) {
        GdkCursor* current = gtk_widget_get_cursor(view->getWidget());
        ASSERT_NE(current, nullptr) << name;
        EXPECT_STREQ(gdk_cursor_get_name(current), name) << name;
    };
    for (const auto tool: {TOOL_SMART_SELECT, TOOL_SELECT_OBJECT, TOOL_SELECT_RECT, TOOL_TEXT, TOOL_PEN}) {
        SCOPED_TRACE(int(tool));
        control->getToolController().selectTool(tool);
        auto stroke = std::make_unique<Stroke>();
        stroke->setWidth(2);
        stroke->addPoint(Point(80, 80));
        stroke->addPoint(Point(180, 180));
        auto selection =
                xoj::test::selectNew(control.get(), page, page->getSelectedLayer(), pageView, std::move(stroke));
        view->setSelection(selection.release());
        cursor->setInsidePage(true);
        event.state = GdkModifierType(0);
        event.type = MOTION_EVENT;
        mouse.move(event);
        expectCursor("all-scroll");
        auto* moveCursor = gtk_widget_get_cursor(view->getWidget());
        g_object_ref(moveCursor);
        event.relative = {double(pagePosition.x + 80), double(pagePosition.y + 80)};
        mouse.move(event);
        EXPECT_NE(gtk_widget_get_cursor(view->getWidget()), moveCursor);
        g_object_unref(moveCursor);
        event.relative = {double(pagePosition.x + 130), double(pagePosition.y + 130)};
        mouse.move(event);
        expectCursor("all-scroll");
        event.type = BUTTON_PRESS_EVENT;
        mouse.press(event);
        expectCursor("grabbing");
        event.type = BUTTON_RELEASE_EVENT;
        mouse.release(event);
        expectCursor("all-scroll");
        if (tool == TOOL_SMART_SELECT || tool == TOOL_SELECT_RECT || tool == TOOL_SELECT_OBJECT) {
            event.state = GDK_SHIFT_MASK;
            event.type = MOTION_EVENT;
            mouse.move(event);
            // Smart Select moves the selection with Shift too, the others add to it
            expectCursor(tool == TOOL_SMART_SELECT ? "all-scroll" : tool == TOOL_SELECT_RECT ? "crosshair" : "default");
            event.state = GdkModifierType(0);
            mouse.move(event);
            expectCursor("all-scroll");
        }
        control->clearSelection();
    }
}

TEST_F(DrawingInteractionTest, smartSelectTextCursorStaysInsideTheEditor) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    auto* view = window->getXournal();
    auto* pageView = view->getViewFor(0);
    auto text = std::make_unique<Text>();
    text->setText("Editable text");
    text->setFont(XojFont("Sans", 20));
    text->move(100, 100);
    auto selection = xoj::test::selectNew(control.get(), page, page->getSelectedLayer(), pageView, std::move(text));
    view->setSelection(selection.release());
    view->getCursor()->setInsidePage(true);
    pageView->onButtonDoublePressEvent(pos(105, 105));
    ASSERT_NE(pageView->getTextEditor(), nullptr);
    pageView->getTextEditor()->mouseReleased();
    auto* display = gtk_widget_get_display(view->getWidget());
    auto expectCursor = [&](const char* name) {
        GdkCursor* current = gtk_widget_get_cursor(view->getWidget());
        ASSERT_NE(current, nullptr) << name;
        EXPECT_STREQ(gdk_cursor_get_name(current), name) << name;
    };
    expectCursor("text");
    pageView->updateHover(pos(105, 105));
    pageView->onMotionNotifyEvent(pos(105, 105));
    expectCursor("text");
    pageView->updateHover(pos(300, 300));
    pageView->onMotionNotifyEvent(pos(300, 300));
    expectCursor("default");
    pageView->updateHover(pos(105, 105));
    expectCursor("text");
    auto press = pos(105, 105);
    press.deviceId = DeviceId(gdk_seat_get_pointer(gdk_display_get_default_seat(display)));
    pageView->onButtonPressEvent(press);
    auto drag = press;
    drag.x = 300;
    drag.y = 300;
    pageView->onMotionNotifyEvent(drag);
    expectCursor("text");
    pageView->onButtonReleaseEvent(drag);
    pageView->updateHover(drag);
    expectCursor("default");
    pageView->updateHover(pos(105, 105));
    pageView->endText();
    expectCursor("default");
}

TEST_F(DrawingInteractionTest, shiftLocksSelectionMovementAndModifiersUpdateWithoutPointerMotion) {
    auto* view = window->getXournal();
    for (double zoom: {0.5, 1.0, 2.0}) {
        SCOPED_TRACE(zoom);
        control->getZoomControl()->setZoom(zoom);
        auto stroke = std::make_unique<Stroke>();
        stroke->setWidth(2);
        stroke->addPoint(Point(100, 100));
        stroke->addPoint(Point(200, 200));
        auto selection = xoj::test::selectNew(control.get(), page, page->getSelectedLayer(), view->getViewFor(0),
                                              std::move(stroke));
        view->setSelection(selection.release());
        auto* selected = view->getSelection();
        const auto start = selected->getSnappedBounds();
        selected->mouseDown(CURSOR_SELECTION_MOVE, 150 * zoom, 150 * zoom);
        selected->mouseMove(180 * zoom, 160 * zoom, false, true);
        EXPECT_NEAR(selected->getSnappedBounds().x, start.x + 30, 1e-8);
        EXPECT_NEAR(selected->getSnappedBounds().y, start.y, 1e-8);
        selected->mouseMove(160 * zoom, 230 * zoom, false, true);
        EXPECT_NEAR(selected->getSnappedBounds().x, start.x + 10, 1e-8);
        EXPECT_NEAR(selected->getSnappedBounds().y, start.y, 1e-8);
        ASSERT_TRUE(view->onKeyReleaseEvent(key(GDK_KEY_Shift_L, GDK_SHIFT_MASK)));
        EXPECT_NEAR(selected->getSnappedBounds().x, start.x + 10, 1e-8);
        EXPECT_NEAR(selected->getSnappedBounds().y, start.y + 80, 1e-8);
        ASSERT_TRUE(view->onKeyPressEvent(key(GDK_KEY_Shift_L)));
        EXPECT_NEAR(selected->getSnappedBounds().x, start.x, 1e-8);
        EXPECT_NEAR(selected->getSnappedBounds().y, start.y + 80, 1e-8);
        selected->mouseMove(90 * zoom, 120 * zoom, false, true);
        EXPECT_NEAR(selected->getSnappedBounds().x, start.x, 1e-8);
        EXPECT_NEAR(selected->getSnappedBounds().y, start.y - 30, 1e-8);
        selected->mouseUp();
        const auto secondStart = selected->getSnappedBounds();
        selected->mouseDown(CURSOR_SELECTION_MOVE, 150 * zoom, 120 * zoom);
        selected->mouseMove(180 * zoom, 130 * zoom, false, true);
        EXPECT_NEAR(selected->getSnappedBounds().x, secondStart.x + 30, 1e-8);
        EXPECT_NEAR(selected->getSnappedBounds().y, secondStart.y, 1e-8);
        selected->mouseUp();
        control->clearSelection();
    }
}

TEST_F(DrawingInteractionTest, shiftMovementPreservesTheLockedCoordinateWithGridSnappingAndAlt) {
    xoj::test::editDocument(*control,
                            [&](const DocumentWrite& write) { page->setBackgroundType(write, PageType("plain")); });
    auto* view = window->getXournal();
    auto stroke = std::make_unique<Stroke>();
    stroke->setWidth(2);
    stroke->addPoint(Point(103, 107));
    stroke->addPoint(Point(203, 207));
    auto selection =
            xoj::test::selectNew(control.get(), page, page->getSelectedLayer(), view->getViewFor(0), std::move(stroke));
    view->setSelection(selection.release());
    auto* selected = view->getSelection();
    const auto start = selected->getSnappedBounds();
    control->getSettings()->setSnapGridSize(20);
    control->getSettings()->setSnapGridTolerance(1);
    control->getSettings()->setSnapGrid(true);
    selected->mouseDown(CURSOR_SELECTION_MOVE, start.x + 5, start.y + 5);
    ASSERT_TRUE(view->onKeyPressEvent(key(GDK_KEY_Shift_L)));
    EXPECT_NEAR(selected->getSnappedBounds().x, start.x, 1e-8);
    EXPECT_NEAR(selected->getSnappedBounds().y, start.y, 1e-8);
    selected->mouseMove(start.x + 41, start.y + 12, false, true);
    EXPECT_NEAR(std::remainder(selected->getSnappedBounds().x, 20), 0, 1e-8);
    EXPECT_NEAR(selected->getSnappedBounds().y, start.y, 1e-8);
    ASSERT_TRUE(view->onKeyPressEvent(key(GDK_KEY_Alt_L, GDK_SHIFT_MASK)));
    EXPECT_NEAR(selected->getSnappedBounds().x, start.x + 36, 1e-8);
    EXPECT_NEAR(selected->getSnappedBounds().y, start.y, 1e-8);
    ASSERT_TRUE(view->onKeyReleaseEvent(key(GDK_KEY_Alt_L, GdkModifierType(GDK_SHIFT_MASK | GDK_ALT_MASK))));
    EXPECT_NEAR(std::remainder(selected->getSnappedBounds().x, 20), 0, 1e-8);
    EXPECT_NEAR(selected->getSnappedBounds().y, start.y, 1e-8);
    selected->mouseUp();
}

TEST_F(DrawingInteractionTest, smartSelectShiftMovementUsesDisplayCoordinatesAndSupportsUndo) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    control->getZoomControl()->setZoom(2);
    auto stroke = std::make_unique<Stroke>();
    stroke->setWidth(2);
    stroke->addPoint(Point(100, 100));
    stroke->addPoint(Point(200, 200));
    xoj::test::editDocument(*control, [&](const DocumentWrite& write) {
        page->getSelectedLayer()->addElement(write, std::move(stroke));
    });
    auto* view = window->getXournal();
    auto* pageView = view->getViewFor(0);
    auto* pointer = gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(view->getWidget())));
    InjectedMouse mouse(GTK_XOURNAL(view->getWidget())->input);
    const auto pagePosition = pageView->getPixelPosition();
    InputEvent event;
    event.device = pointer;
    event.deviceClass = INPUT_DEVICE_MOUSE;
    event.deviceId = DeviceId(pointer);
    event.button = 1;
    event.timestamp = 1000;
    event.absolute = {260, 260};
    event.relative = {double(pagePosition.x + 260), double(pagePosition.y + 260)};
    event.type = BUTTON_PRESS_EVENT;
    mouse.press(event);
    ASSERT_NE(view->getSelection(), nullptr);
    const auto start = view->getSelection()->getSnappedBounds();
    event.type = MOTION_EVENT;
    event.state = GDK_SHIFT_MASK;
    event.absolute = {360, 290};
    event.relative = {double(pagePosition.x + 360), double(pagePosition.y + 290)};
    mouse.move(event);
    EXPECT_NEAR(view->getSelection()->getSnappedBounds().x, start.x + 50, 1e-8);
    EXPECT_NEAR(view->getSelection()->getSnappedBounds().y, start.y, 1e-8);
    event.type = BUTTON_RELEASE_EVENT;
    mouse.release(event);
    control->clearSelection();
    ASSERT_TRUE(control->getUndoRedoHandler()->canUndo());
    control->getUndoRedoHandler()->undo();
    auto elements = page->getSelectedLayer()->getElementsView();
    ASSERT_EQ(elements.size(), 1);
    const auto* restored = dynamic_cast<const Stroke*>(elements.front());
    ASSERT_NE(restored, nullptr);
    EXPECT_NEAR(restored->getPoint(0).x, 100, 1e-8);
    EXPECT_NEAR(restored->getPoint(0).y, 100, 1e-8);
    control->getUndoRedoHandler()->redo();
    const auto redoneElements = page->getSelectedLayer()->getElementsView();
    const auto* moved = dynamic_cast<const Stroke*>(redoneElements.front());
    ASSERT_NE(moved, nullptr);
    EXPECT_NEAR(moved->getPoint(0).x, 150, 1e-8);
    EXPECT_NEAR(moved->getPoint(0).y, 100, 1e-8);
}

TEST_F(DrawingInteractionTest, smartSelectShiftRectangleStillAddsToTheExistingSelection) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    auto* view = window->getXournal();
    auto* pageView = view->getViewFor(0);
    auto first = std::make_unique<Stroke>();
    first->addPoint(Point(100, 100));
    first->addPoint(Point(150, 150));
    auto selection = xoj::test::selectNew(control.get(), page, page->getSelectedLayer(), pageView, std::move(first));
    view->setSelection(selection.release());
    auto second = std::make_unique<Stroke>();
    second->addPoint(Point(300, 300));
    second->addPoint(Point(350, 350));
    page->getSelectedLayer()->addElement(xoj::test::writeTo(*page->getSelectedLayer()), std::move(second));
    auto press = pos(280, 280, GDK_SHIFT_MASK);
    press.deviceId =
            DeviceId(gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(view->getWidget()))));
    pageView->onButtonPressEvent(press);
    auto drag = press;
    drag.x = 370;
    drag.y = 370;
    pageView->onMotionNotifyEvent(drag);
    pageView->onButtonReleaseEvent(drag);
    ASSERT_NE(view->getSelection(), nullptr);
    EXPECT_EQ(view->getSelection()->getElementsView().size(), 2);
}

TEST_F(DrawingInteractionTest, rectangleModifiersChangeTheLivePreview) {
    auto shape = shapeTool(ShapeToolKind::Rectangle);
    shape.onButtonPressEvent(pos(100, 100), 1);
    shape.onMotionNotifyEvent(pos(140, 120), 1);
    ASSERT_NE(shape.getPreview(), nullptr);
    EXPECT_DOUBLE_EQ(frame(shape).centre.x, 120);
    EXPECT_DOUBLE_EQ(frame(shape).height, 20);
    shape.onKeyPressEvent(key(GDK_KEY_Shift_L));
    EXPECT_DOUBLE_EQ(frame(shape).height, 40);
    shape.onKeyPressEvent(key(GDK_KEY_Alt_L, GDK_SHIFT_MASK));
    EXPECT_DOUBLE_EQ(frame(shape).centre.x, 100);
    EXPECT_DOUBLE_EQ(frame(shape).centre.y, 100);
    EXPECT_DOUBLE_EQ(frame(shape).width, 80);
    shape.onKeyReleaseEvent(key(GDK_KEY_Shift_L, GdkModifierType(GDK_SHIFT_MASK | GDK_ALT_MASK)));
    EXPECT_DOUBLE_EQ(frame(shape).height, 40);
    EXPECT_DOUBLE_EQ(frame(shape).width, 80);
    shape.onSequenceCancelEvent();
}

TEST_F(DrawingInteractionTest, centeredCircleFitsItsDragBox) {
    auto shape = shapeTool(ShapeToolKind::Ellipse);
    shape.onButtonPressEvent(pos(100, 100), 1);
    shape.onMotionNotifyEvent(pos(140, 120, GdkModifierType(GDK_SHIFT_MASK | GDK_ALT_MASK)), 1);
    ASSERT_NE(shape.getPreview(), nullptr);
    EXPECT_EQ(shape.getPreview()->getKind(), ShapeKind::Ellipse);
    EXPECT_DOUBLE_EQ(frame(shape).centre.x, 100);
    EXPECT_DOUBLE_EQ(frame(shape).centre.y, 100);
    EXPECT_DOUBLE_EQ(frame(shape).width, 80);
    EXPECT_DOUBLE_EQ(frame(shape).height, 80);
    shape.onSequenceCancelEvent();
}

TEST_F(DrawingInteractionTest, linesSnapTo15DegreesAndSupportCenteredDrawing) {
    auto shape = shapeTool(ShapeToolKind::Line);
    shape.onButtonPressEvent(pos(100, 100), 1);
    shape.onMotionNotifyEvent(pos(140, 130, GdkModifierType(GDK_SHIFT_MASK | GDK_ALT_MASK)), 1);
    ASSERT_NE(shape.getPreview(), nullptr);
    const auto& points = shape.getPreview()->getPoints();
    ASSERT_EQ(points.size(), 2U);
    // 36.9 degrees from the press: the nearest multiple of 15 is 30, at the pointer's distance
    EXPECT_NEAR(std::atan2(points[1].y - 100, points[1].x - 100), std::numbers::pi / 6, 1e-8);
    EXPECT_NEAR(std::hypot(points[1].x - 100, points[1].y - 100), 50, 1e-8);
    EXPECT_NEAR((points[0].x + points[1].x) / 2, 100, 1e-8);
    EXPECT_NEAR((points[0].y + points[1].y) / 2, 100, 1e-8);
    shape.onSequenceCancelEvent();
}

TEST_F(DrawingInteractionTest, spaceMovesTheUnfinishedRectangleWithoutResizing) {
    auto shape = shapeTool(ShapeToolKind::Rectangle);
    shape.onButtonPressEvent(pos(100, 100), 1);
    shape.onMotionNotifyEvent(pos(140, 120), 1);
    ASSERT_TRUE(shape.onKeyPressEvent(key(GDK_KEY_space)));
    shape.onMotionNotifyEvent(pos(150, 135), 1);
    EXPECT_DOUBLE_EQ(frame(shape).centre.x, 130);
    EXPECT_DOUBLE_EQ(frame(shape).centre.y, 125);
    EXPECT_DOUBLE_EQ(frame(shape).width, 40);
    EXPECT_DOUBLE_EQ(frame(shape).height, 20);
    shape.onKeyReleaseEvent(key(GDK_KEY_space));
    shape.onMotionNotifyEvent(pos(160, 145), 1);
    EXPECT_DOUBLE_EQ(frame(shape).width, 50);
    EXPECT_DOUBLE_EQ(frame(shape).height, 30);
    shape.onSequenceCancelEvent();
}

TEST_F(DrawingInteractionTest, escapeCancelsWithoutAnUndoEntryEvenAfterPointerRelease) {
    auto shape = shapeTool(ShapeToolKind::Rectangle);
    shape.onButtonPressEvent(pos(100, 100), 1);
    shape.onMotionNotifyEvent(pos(140, 120), 1);
    ASSERT_TRUE(shape.onKeyPressEvent(key(GDK_KEY_Escape)));
    shape.onMotionNotifyEvent(pos(180, 180), 1);
    shape.onButtonReleaseEvent(pos(180, 180), 1);
    EXPECT_EQ(shape.getPreview(), nullptr);
    EXPECT_TRUE(page->getSelectedLayer()->getElementsView().size() == 0);
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
}

TEST_F(DrawingInteractionTest, completedShapeIsOneUndoStep) {
    auto shape = shapeTool(ShapeToolKind::Rectangle);
    shape.onButtonPressEvent(pos(100, 100), 1);
    shape.onMotionNotifyEvent(pos(140, 120), 1);
    shape.onButtonReleaseEvent(pos(150, 130), 1);
    ASSERT_EQ(page->getSelectedLayer()->getElementsView().size(), 1);
    const auto* inserted = dynamic_cast<const Shape*>(page->getSelectedLayer()->getElementsView().front());
    ASSERT_NE(inserted, nullptr);
    EXPECT_EQ(inserted->getKind(), ShapeKind::Rectangle);
    EXPECT_DOUBLE_EQ(inserted->getFrame().width, 50);
    control->getUndoRedoHandler()->undo();
    EXPECT_TRUE(page->getSelectedLayer()->getElementsView().size() == 0);
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
}

TEST_F(DrawingInteractionTest, clickWithTheShapeToolInsertsNothing) {
    auto shape = shapeTool(ShapeToolKind::Arrow);
    shape.onButtonPressEvent(pos(100, 100), 1);
    shape.onButtonReleaseEvent(pos(100.2, 100.2), 1);
    EXPECT_TRUE(page->getSelectedLayer()->getElementsView().size() == 0);
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
}

TEST_F(DrawingInteractionTest, shapeToolArrowBindsBothEnds) {
    ShapeStyle style;
    style.width = 2.0;
    auto boxAOwned = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 60, 40, 0}, Color(0xff000000U), style);
    auto boxBOwned = Shape::makeClosed(ShapeKind::Rectangle, {{300, 100}, 60, 40, 0}, Color(0xff000000U), style);
    const Shape* boxA = boxAOwned.get();
    const Shape* boxB = boxBOwned.get();
    page->getSelectedLayer()->addElement(xoj::test::writeTo(*page->getSelectedLayer()), std::move(boxAOwned));
    page->getSelectedLayer()->addElement(xoj::test::writeTo(*page->getSelectedLayer()), std::move(boxBOwned));

    auto shape = shapeTool(ShapeToolKind::Arrow);
    // Start in box A's right border band (x = 128, outline at x = 130)
    shape.onButtonPressEvent(pos(128, 100), 1);
    shape.onMotionNotifyEvent(pos(200, 100), 1);
    shape.onMotionNotifyEvent(pos(265, 100), 1);  // 5 px left of box B's left edge
    ASSERT_NE(shape.getPreview(), nullptr);
    EXPECT_EQ(shape.getBindHighlights().size(), 2U);
    shape.onButtonReleaseEvent(pos(265, 100), 1);

    const auto elems = page->getSelectedLayer()->getElementsView();
    ASSERT_EQ(elems.size(), 3U);
    const auto* arrow = dynamic_cast<const Shape*>(elems.back());
    ASSERT_NE(arrow, nullptr);
    EXPECT_EQ(arrow->getBinding(ShapeEnd::Start).target, boxA->getId());
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, boxB->getId());
    EXPECT_NEAR(arrow->getPoints()[0].x, 130.0 + xoj::shape::BINDING_GAP + style.width / 2.0, 1e-6);
    EXPECT_NEAR(arrow->getPoints()[0].y, 100.0, 1e-6);
    EXPECT_NEAR(arrow->getPoints()[1].x, 270.0 - xoj::shape::BINDING_GAP - style.width / 2.0, 1e-6);
    EXPECT_NEAR(arrow->getPoints()[1].y, 100.0, 1e-6);
}

TEST_F(DrawingInteractionTest, shapeToolCtrlSuppressesBinding) {
    ShapeStyle style;
    style.width = 2.0;
    auto boxAOwned = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 60, 40, 0}, Color(0xff000000U), style);
    auto boxBOwned = Shape::makeClosed(ShapeKind::Rectangle, {{300, 100}, 60, 40, 0}, Color(0xff000000U), style);
    const Shape* boxA = boxAOwned.get();
    const Shape* boxB = boxBOwned.get();
    page->getSelectedLayer()->addElement(xoj::test::writeTo(*page->getSelectedLayer()), std::move(boxAOwned));
    page->getSelectedLayer()->addElement(xoj::test::writeTo(*page->getSelectedLayer()), std::move(boxBOwned));

    // Ctrl held throughout suppresses both ends
    {
        auto shape = shapeTool(ShapeToolKind::Arrow);
        shape.onButtonPressEvent(pos(128, 100, GDK_CONTROL_MASK), 1);
        shape.onMotionNotifyEvent(pos(272, 100, GDK_CONTROL_MASK), 1);
        shape.onButtonReleaseEvent(pos(272, 100, GDK_CONTROL_MASK), 1);
        const auto* arrow = dynamic_cast<const Shape*>(page->getSelectedLayer()->getElementsView().back());
        ASSERT_NE(arrow, nullptr);
        EXPECT_EQ(arrow->getBinding(ShapeEnd::Start).target, 0U);
        EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, 0U);
    }

    // Pressing without Ctrl and holding Ctrl at release suppresses only the end being placed
    {
        auto shape = shapeTool(ShapeToolKind::Arrow);
        shape.onButtonPressEvent(pos(128, 100), 1);
        shape.onMotionNotifyEvent(pos(272, 100), 1);
        shape.onButtonReleaseEvent(pos(272, 100, GDK_CONTROL_MASK), 1);
        const auto* arrow = dynamic_cast<const Shape*>(page->getSelectedLayer()->getElementsView().back());
        ASSERT_NE(arrow, nullptr);
        EXPECT_EQ(arrow->getBinding(ShapeEnd::Start).target, boxA->getId());
        EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, 0U);
    }

    // Pressing with Ctrl latches suppression for the start end even if Ctrl is released before the end
    {
        auto shape = shapeTool(ShapeToolKind::Arrow);
        shape.onButtonPressEvent(pos(128, 100, GDK_CONTROL_MASK), 1);
        shape.onMotionNotifyEvent(pos(272, 100), 1);
        shape.onButtonReleaseEvent(pos(272, 100), 1);
        const auto* arrow = dynamic_cast<const Shape*>(page->getSelectedLayer()->getElementsView().back());
        ASSERT_NE(arrow, nullptr);
        EXPECT_EQ(arrow->getBinding(ShapeEnd::Start).target, 0U);
        EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, boxB->getId());
    }
}

TEST_F(DrawingInteractionTest, shapeToolSameTargetTwiceBindsOnce) {
    ShapeStyle style;
    style.width = 2.0;
    auto boxOwned = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 60, 40, 0}, Color(0xff000000U), style);
    const Shape* box = boxOwned.get();
    page->getSelectedLayer()->addElement(xoj::test::writeTo(*page->getSelectedLayer()), std::move(boxOwned));

    auto shape = shapeTool(ShapeToolKind::Arrow);
    // Start in box's left border band (x = 74, outline at x = 70), drag to right border band (x = 126, outline x = 130)
    shape.onButtonPressEvent(pos(74, 95), 1);
    shape.onMotionNotifyEvent(pos(126, 110), 1);
    shape.onButtonReleaseEvent(pos(126, 110), 1);

    const auto elems = page->getSelectedLayer()->getElementsView();
    ASSERT_EQ(elems.size(), 2U);
    const auto* arrow = dynamic_cast<const Shape*>(elems.back());
    ASSERT_NE(arrow, nullptr);
    EXPECT_EQ(arrow->getBinding(ShapeEnd::Start).target, box->getId());
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, 0U);
}

TEST_F(DrawingInteractionTest, aPressJustBeyondAMarkedShapeStillBindsToIt) {
    ShapeStyle style;
    style.width = 2.0;
    auto boxOwned = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 60, 40, 0}, Color(0xff000000U), style);
    const Shape* box = boxOwned.get();
    page->getSelectedLayer()->addElement(xoj::test::writeTo(*page->getSelectedLayer()), std::move(boxOwned));

    auto* pageView = window->getXournal()->getViewFor(0);
    control->getToolController().selectTool(TOOL_SHAPE);
    control->getToolHandler()->setShapeKind(ShapeToolKind::Arrow);

    // The right edge is at x=130: x=150 is beyond BIND_SNAP_PX of it, but within BIND_HYSTERESIS_PX
    auto startTargetOfAnArrowFrom150 = [&] {
        pageView->onButtonPressEvent(pos(150, 100));
        pageView->onMotionNotifyEvent(pos(250, 100));
        pageView->onButtonReleaseEvent(pos(250, 100));
        const Element* last = *page->getSelectedLayer()->getElementsView().rbegin();
        const auto* arrow = dynamic_cast<const Shape*>(last);
        return arrow && arrow != box ? arrow->getBinding(ShapeEnd::Start).target : ShapeId(-1);
    };

    EXPECT_EQ(startTargetOfAnArrowFrom150(), 0U) << "no shape was marked";

    pageView->updateHover(pos(128, 100));
    ASSERT_TRUE(pageView->getHoverBindHighlight().has_value());
    EXPECT_EQ(startTargetOfAnArrowFrom150(), box->getId()) << "the marked shape";
}

TEST_F(DrawingInteractionTest, linearShapeToolHoverShowsPerimeterBindHighlight) {
    ShapeStyle style;
    style.width = 2.0;
    auto boxOwned = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 60, 40, 0}, Color(0xff000000U), style);
    const Shape* box = boxOwned.get();
    page->getSelectedLayer()->addElement(xoj::test::writeTo(*page->getSelectedLayer()), std::move(boxOwned));

    ShapeStyle ghostStyle;
    ghostStyle.width = 2.0;
    ghostStyle.opacity = 0.0;
    auto ghostOwned = Shape::makeClosed(ShapeKind::Rectangle, {{300, 100}, 60, 40, 0}, Color(0xff000000U), ghostStyle);
    page->getSelectedLayer()->addElement(xoj::test::writeTo(*page->getSelectedLayer()), std::move(ghostOwned));

    auto* tools = control->getToolHandler();
    auto* pageView = window->getXournal()->getViewFor(0);
    control->getToolController().selectTool(TOOL_SHAPE);
    tools->setShapeKind(ShapeToolKind::Arrow);

    // Hovering inside the border band of a bindable closed shape sets outline + perimeter landing dot
    // Box is 60x40 centered at (100, 100) -> x in [70, 130], y in [80, 120]
    pageView->updateHover(pos(128, 100));
    ASSERT_TRUE(pageView->getHoverBindHighlight().has_value());
    ASSERT_TRUE(pageView->getHoverBindHighlight()->landing.has_value());
    const auto expectedRight = xoj::shape::anchoredBoundPoint(*box, xoj::shape::computeAnchor(*box, {128, 100}));
    EXPECT_NEAR(pageView->getHoverBindHighlight()->landing->x, expectedRight.x, 1e-6);
    EXPECT_NEAR(pageView->getHoverBindHighlight()->landing->y, expectedRight.y, 1e-6);
    EXPECT_GE(pageView->getHoverBindHighlight()->outline.pts.size(), 3U);

    // Dead centre of the 60x40 box is > BIND_SNAP_PX from every edge: no bind highlight (free interior)
    pageView->updateHover(pos(100, 100));
    EXPECT_FALSE(pageView->getHoverBindHighlight().has_value());

    // Hovering slightly outside within snap distance also highlights it (left edge is at x=70)
    pageView->updateHover(pos(65, 100));
    ASSERT_TRUE(pageView->getHoverBindHighlight().has_value());
    ASSERT_TRUE(pageView->getHoverBindHighlight()->landing.has_value());
    const auto expectedLeft = xoj::shape::anchoredBoundPoint(*box, xoj::shape::computeAnchor(*box, {65, 100}));
    EXPECT_NEAR(pageView->getHoverBindHighlight()->landing->x, expectedLeft.x, 1e-6);
    EXPECT_NEAR(pageView->getHoverBindHighlight()->landing->y, expectedLeft.y, 1e-6);

    // Line tool also highlights on hover with perimeter landing dot
    tools->setShapeKind(ShapeToolKind::Line);
    pageView->updateHover(pos(128, 100));
    ASSERT_TRUE(pageView->getHoverBindHighlight().has_value());
    EXPECT_TRUE(pageView->getHoverBindHighlight()->landing.has_value());

    // Double arrow tool also highlights on hover with perimeter landing dot
    tools->setShapeKind(ShapeToolKind::DoubleArrow);
    pageView->updateHover(pos(128, 100));
    ASSERT_TRUE(pageView->getHoverBindHighlight().has_value());
    EXPECT_TRUE(pageView->getHoverBindHighlight()->landing.has_value());

    // Moving away clears it
    pageView->updateHover(pos(200, 260));
    EXPECT_FALSE(pageView->getHoverBindHighlight().has_value());

    // Hovering an opacity-0 shape does not highlight (even on its border)
    pageView->updateHover(pos(328, 100));
    EXPECT_FALSE(pageView->getHoverBindHighlight().has_value());

    // Holding Ctrl clears it
    pageView->updateHover(pos(128, 100));
    ASSERT_TRUE(pageView->getHoverBindHighlight().has_value());
    pageView->updateHover(pos(128, 100, GDK_CONTROL_MASK));
    EXPECT_FALSE(pageView->getHoverBindHighlight().has_value());

    // Switching to a closed shape kind (Rectangle) clears it
    pageView->updateHover(pos(128, 100));
    ASSERT_TRUE(pageView->getHoverBindHighlight().has_value());
    tools->setShapeKind(ShapeToolKind::Rectangle);
    pageView->updateHover(pos(128, 100));
    EXPECT_FALSE(pageView->getHoverBindHighlight().has_value());

    // Starting a press clears hover highlight so drag preview takes over cleanly
    tools->setShapeKind(ShapeToolKind::Arrow);
    pageView->updateHover(pos(128, 100));
    ASSERT_TRUE(pageView->getHoverBindHighlight().has_value());
    auto* display = gtk_widget_get_display(window->getXournal()->getWidget());
    auto press = pos(128, 100);
    press.deviceId = DeviceId(gdk_seat_get_pointer(gdk_display_get_default_seat(display)));
    pageView->onButtonPressEvent(press);
    EXPECT_FALSE(pageView->getHoverBindHighlight().has_value());
    pageView->onButtonReleaseEvent(press);
}

TEST_F(DrawingInteractionTest, shapeToolTinyDragInsideClosedShapeInsertsNothing) {
    ShapeStyle style;
    style.width = 2.0;
    page->getSelectedLayer()->addElement(
            xoj::test::writeTo(*page->getSelectedLayer()),
            Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 60, 40, 0}, Color(0xff000000U), style));

    // Tiny drag (< MIN_SHAPE_SIZE) inside a closed shape must not insert a backwards arrow
    {
        auto shape = shapeTool(ShapeToolKind::Arrow);
        shape.onButtonPressEvent(pos(100, 100), 1);
        shape.onMotionNotifyEvent(pos(100.3, 100.2), 1);
        shape.onButtonReleaseEvent(pos(100.3, 100.2), 1);
        EXPECT_EQ(page->getSelectedLayer()->getElementsView().size(), 1U);
        EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
    }

    // Stationary click + Shift key tap inside a closed shape must not insert a backwards arrow
    {
        auto shape = shapeTool(ShapeToolKind::Arrow);
        shape.onButtonPressEvent(pos(100, 100), 1);
        shape.onKeyPressEvent(key(GDK_KEY_Shift_L));
        shape.onKeyReleaseEvent(key(GDK_KEY_Shift_L, GDK_SHIFT_MASK));
        shape.onButtonReleaseEvent(pos(100, 100), 1);
        EXPECT_EQ(page->getSelectedLayer()->getElementsView().size(), 1U);
        EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
    }
}

TEST_F(DrawingInteractionTest, shapeToolShiftSnapWithBoundStartSnapsAboutTargetCentre) {
    ShapeStyle style;
    style.width = 2.0;
    auto boxOwned = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 60, 40, 0}, Color(0xff000000U), style);
    const Shape* box = boxOwned.get();
    page->getSelectedLayer()->addElement(xoj::test::writeTo(*page->getSelectedLayer()), std::move(boxOwned));

    // Press off-centre inside box (75, 115), drag with Shift to (250, 140)
    auto shape = shapeTool(ShapeToolKind::Arrow);
    shape.onButtonPressEvent(pos(75, 115), 1);
    shape.onMotionNotifyEvent(pos(250, 140, GDK_SHIFT_MASK), 1);
    shape.onButtonReleaseEvent(pos(250, 140, GDK_SHIFT_MASK), 1);

    const auto elems = page->getSelectedLayer()->getElementsView();
    ASSERT_EQ(elems.size(), 2U);
    const auto* arrow = dynamic_cast<const Shape*>(elems.back());
    ASSERT_NE(arrow, nullptr);
    EXPECT_EQ(arrow->getBinding(ShapeEnd::Start).target, box->getId());
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, 0U);
    const auto& p0 = arrow->getPoints()[0];
    const auto& p1 = arrow->getPoints()[1];
    const double step = std::atan2(p1.y - p0.y, p1.x - p0.x) / (std::numbers::pi / 12.0);
    EXPECT_NEAR(step, std::round(step), 1e-6) << "final arrow angle must be a true 15° multiple";
}

TEST_F(DrawingInteractionTest, shiftClickConnectsAtTheSelectedWidthAndSupportsUndo) {
    StraightLineConstraintState state;
    {
        StrokeHandler first(control.get(), page, state);
        first.onButtonPressEvent(pos(100, 100), 1);
        first.onButtonReleaseEvent(pos(100, 100), 1);
    }
    {
        StrokeHandler line(control.get(), page, state);
        line.onButtonPressEvent(pos(150, 130, GDK_SHIFT_MASK), 1);
        line.onButtonReleaseEvent(pos(150, 130, GDK_SHIFT_MASK), 1);
    }
    ASSERT_EQ(page->getSelectedLayer()->getElementsView().size(), 2);
    const auto* stroke = dynamic_cast<const Stroke*>(page->getSelectedLayer()->getElementsView().back());
    ASSERT_NE(stroke, nullptr);
    ASSERT_EQ(stroke->getPointCount(), 2);
    EXPECT_DOUBLE_EQ(stroke->getPoint(0).x, 100);
    EXPECT_DOUBLE_EQ(stroke->getPoint(1).x, 150);
    EXPECT_DOUBLE_EQ(stroke->getPoint(1).y, 130);
    EXPECT_FALSE(stroke->hasPressure());
    control->getUndoRedoHandler()->undo();
    EXPECT_EQ(page->getSelectedLayer()->getElementsView().size(), 1);
}

TEST_F(DrawingInteractionTest, heldSpaceAndWidthShortcutsPreserveTheTool) {
    auto* view = window->getXournal();
    const auto before = control->getToolHandler()->getToolType();
    const auto size = control->getToolHandler()->getSize();
    ASSERT_TRUE(view->onKeyPressEvent(key(GDK_KEY_space)));
    EXPECT_TRUE(view->isSpacePanHeld());
    EXPECT_EQ(control->getToolHandler()->getToolType(), before);
    ASSERT_TRUE(view->onKeyReleaseEvent(key(GDK_KEY_space)));
    EXPECT_FALSE(view->isSpacePanHeld());
    view->onKeyPressEvent(key(GDK_KEY_bracketright));
    EXPECT_EQ(control->getToolHandler()->getSize(), std::min(int(size) + 1, int(TOOL_SIZE_VERY_THICK)));
    view->releaseSpacePan();
}

TEST_F(DrawingInteractionTest, bareKeysSelectToolsAndChangeDrawingState) {
    auto* canvas = window->getXournal()->getWidget();
    ASSERT_TRUE(gtk_widget_grab_focus(canvas));
    auto* tools = control->getToolHandler();
    const auto press = [&](guint keyval, GdkModifierType state = GdkModifierType(0)) {
        return xoj::keys::handleBareKey(control.get(), keyval, state);
    };
    const std::pair<guint, ToolType> toolKeys[] = {
            {GDK_KEY_v, TOOL_SMART_SELECT}, {GDK_KEY_g, TOOL_HAND},
            {GDK_KEY_h, TOOL_HIGHLIGHTER},  {GDK_KEY_e, TOOL_ERASER},
            {GDK_KEY_t, TOOL_TEXT},         {GDK_KEY_m, TOOL_LATEX},
            {GDK_KEY_i, TOOL_TEXT},         {GDK_KEY_l, TOOL_LASER_POINTER_PEN},
            {GDK_KEY_p, TOOL_PEN},
    };
    for (const auto& [keyval, tool]: toolKeys) {
        EXPECT_TRUE(press(keyval)) << keyval;
        EXPECT_EQ(tools->getToolType(), tool);
    }
    EXPECT_TRUE(press(GDK_KEY_I, GDK_SHIFT_MASK));
    EXPECT_EQ(tools->getToolType(), TOOL_IMAGE);
    EXPECT_TRUE(press(GDK_KEY_p));
    EXPECT_FALSE(press(GDK_KEY_h, GDK_CONTROL_MASK));
    EXPECT_FALSE(press(GDK_KEY_H, GDK_SHIFT_MASK));
    EXPECT_EQ(tools->getToolType(), TOOL_PEN);

    // Shape keys select the Shape tool with that kind; P goes back to the freehand pen
    EXPECT_TRUE(press(GDK_KEY_r));
    EXPECT_EQ(tools->getToolType(), TOOL_SHAPE);
    EXPECT_EQ(tools->getShapeKind(), ShapeToolKind::Rectangle);
    EXPECT_TRUE(press(GDK_KEY_o));
    EXPECT_EQ(tools->getToolType(), TOOL_SHAPE);
    EXPECT_EQ(tools->getShapeKind(), ShapeToolKind::Ellipse);
    EXPECT_TRUE(press(GDK_KEY_a));
    EXPECT_EQ(tools->getShapeKind(), ShapeToolKind::Arrow);
    EXPECT_TRUE(press(GDK_KEY_p));
    EXPECT_EQ(tools->getToolType(), TOOL_PEN);
    EXPECT_EQ(tools->getDrawingType(), DRAWING_TYPE_DEFAULT);

    const auto& palette = control->getPalette();
    for (guint i = 0; i < 10; ++i) {
        EXPECT_TRUE(press(GDK_KEY_0 + (i + 1) % 10));
        EXPECT_EQ(tools->getColorMaskAlpha(), palette.getColorAt(i % palette.size()).getColor());
    }
    tools->setSize(TOOL_SIZE_VERY_FINE);
    EXPECT_TRUE(press(GDK_KEY_bracketleft));
    EXPECT_EQ(tools->getSize(), TOOL_SIZE_VERY_FINE);
    EXPECT_TRUE(press(GDK_KEY_bracketright));
    EXPECT_EQ(tools->getSize(), TOOL_SIZE_FINE);
    tools->setSize(TOOL_SIZE_VERY_THICK);
    EXPECT_TRUE(press(GDK_KEY_bracketright));
    EXPECT_EQ(tools->getSize(), TOOL_SIZE_VERY_THICK);

    const bool wasFilled = tools->getFill() != -1;
    EXPECT_TRUE(press(GDK_KEY_f));
    EXPECT_NE(tools->getFill() != -1, wasFilled);
    EXPECT_TRUE(press(GDK_KEY_f));
    EXPECT_EQ(tools->getFill() != -1, wasFilled);
}

TEST_F(DrawingInteractionTest, bareQuestionMarkDispatchesTheOptionalShortcutSheetAction) {
    auto* view = window->getXournal();
    ASSERT_TRUE(gtk_widget_grab_focus(view->getWidget()));
    auto* actions = G_ACTION_MAP(window->getWindow());
    g_action_map_remove_action(actions, "show-shortcuts");
    EXPECT_FALSE(view->onKeyPressEvent(key(GDK_KEY_question, GDK_SHIFT_MASK)));
    bool activated = false;
    auto* action = g_simple_action_new("show-shortcuts", nullptr);
    g_signal_connect(action, "activate",
                     G_CALLBACK(+[](GSimpleAction*, GVariant*, gpointer data) { *static_cast<bool*>(data) = true; }),
                     &activated);
    g_action_map_add_action(actions, G_ACTION(action));
    g_object_unref(action);

    EXPECT_TRUE(view->onKeyPressEvent(key(GDK_KEY_question, GDK_SHIFT_MASK)));
    EXPECT_TRUE(activated);
    g_action_map_remove_action(actions, "show-shortcuts");
}

TEST_F(DrawingInteractionTest, bareKeysRespectTextAndSearchFocus) {
    auto* view = window->getXournal();
    ASSERT_TRUE(gtk_widget_grab_focus(view->getWidget()));
    auto* pageView = view->getViewFor(0);
    ASSERT_TRUE(view->onKeyPressEvent(key(GDK_KEY_t)));
    pageView->onButtonPressEvent(pos(120, 120));
    pageView->onButtonReleaseEvent(pos(120, 120));
    ASSERT_NE(control->getTextEditor(), nullptr);
    EXPECT_FALSE(xoj::keys::handleBareKey(control.get(), GDK_KEY_p, GdkModifierType(0)));
    EXPECT_STREQ(gtk_label_get_text(GTK_LABEL(window->get("statusHint"))), "Esc finish · Ctrl+B bold");
    view->onKeyPressEvent(key(GDK_KEY_Escape));
    ASSERT_EQ(control->getTextEditor(), nullptr);

    control->getActionDatabase()->fireActivateAction(Action::SEARCH);
    EXPECT_FALSE(xoj::keys::handleBareKey(control.get(), GDK_KEY_p, GdkModifierType(0)));
    EXPECT_EQ(control->getToolHandler()->getToolType(), TOOL_TEXT);
}

TEST_F(DrawingInteractionTest, statusLineReportsToolPageLayerAndZoom) {
    auto* view = window->getXournal();
    ASSERT_TRUE(gtk_widget_grab_focus(view->getWidget()));
    ASSERT_TRUE(view->onKeyPressEvent(key(GDK_KEY_g)));
    EXPECT_STREQ(gtk_label_get_text(GTK_LABEL(window->get("statusTool"))), "Hand");
    EXPECT_STREQ(gtk_label_get_text(GTK_LABEL(window->get("statusHint"))), "Drag to pan");
    EXPECT_STREQ(gtk_button_get_label(GTK_BUTTON(window->get("statusPage"))), "Page 1 of 1");

    auto* zoom = control->getZoomControl();
    zoom->setZoom(zoom->getZoom100Value() * 1.25);
    EXPECT_STREQ(gtk_button_get_label(GTK_BUTTON(window->get("statusZoom"))), "125%");

    control->getActionDatabase()->fireActivateAction(Action::NEW_PAGE_AFTER);
    control->getScrollHandler()->scrollToPage(1);
    EXPECT_STREQ(gtk_button_get_label(GTK_BUTTON(window->get("statusPage"))), "Page 2 of 2");

    auto* layerBox = gtk_widget_get_first_child(window->get("statusLayer"));
    auto* layerMenu = GTK_MENU_BUTTON(gtk_widget_get_first_child(layerBox));
    auto* layerName = GTK_LABEL(gtk_menu_button_get_child(layerMenu));
    control->getLayerController()->renameLayer(control->getLayerController()->getCurrentLayerId(), "Notes");
    EXPECT_STREQ(gtk_label_get_text(layerName), "Notes");
}

TEST_F(DrawingInteractionTest, pdfColorControlsDoNotChangeTheSelectedTool) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    const auto penColor = control->getToolHandler()->getTool(TOOL_PEN).getColor();
    window->getPdfToolbox()->pickHighlightColor(Color(26, 77, 230));
    EXPECT_EQ(control->getToolHandler()->getToolType(), TOOL_SMART_SELECT);
    EXPECT_EQ(control->getToolHandler()->getTool(TOOL_HIGHLIGHTER).getColor().blue, 230);
    EXPECT_EQ(control->getToolHandler()->getTool(TOOL_PEN).getColor(), penColor);
}

TEST_F(DrawingInteractionTest, existingHighlightCanBeRecoloredWithoutReselectingPdfText) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    auto highlight = std::make_unique<Stroke>();
    highlight->setToolType(StrokeTool::HIGHLIGHTER);
    highlight->setColor(Colors::yellow);
    highlight->setFill(80);
    highlight->setWidth(12);
    highlight->addPoint(Point(80, 80));
    highlight->addPoint(Point(180, 80));
    const auto* raw = highlight.get();
    page->getSelectedLayer()->addElement(DocumentWrite(*control->getDocument()), std::move(highlight));
    page->fireElementChanged(raw);
    auto* view = window->getXournal();
    auto selected = SelectionFactory::createFromElementOnActiveLayer(control.get(), page, view->getViewFor(0), raw);
    view->setSelection(selected.release());
    window->getPdfToolbox()->showForObjectSelection(100, 100);
    EXPECT_FALSE(window->getPdfToolbox()->isHidden());
    EXPECT_FALSE(gtk_widget_get_visible(window->get("pdfTbTextActions")));
    window->getPdfToolbox()->pickHighlightColor(Color(0, 255, 0));
    EXPECT_EQ(raw->getColor(), Color(0, 255, 0));
    EXPECT_EQ(raw->getFill(), 80);
    EXPECT_EQ(control->getToolHandler()->getToolType(), TOOL_SMART_SELECT);
    control->clearSelection();
    control->getUndoRedoHandler()->undo();
    EXPECT_EQ(raw->getColor(), Colors::yellow);
}

TEST_F(DrawingInteractionTest, temporaryPanDoesNotCreateInkThroughTheInputPipeline) {
    window->show(nullptr);
    while (g_main_context_iteration(nullptr, false)) {}
    auto* view = window->getXournal();
    InjectedMouse mouse(GTK_XOURNAL(view->getWidget())->input);
    auto* pointer = gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(view->getWidget())));
    InputEvent event;
    event.device = pointer;
    event.deviceClass = INPUT_DEVICE_MOUSE;
    event.deviceId = DeviceId(pointer);
    event.button = 1;
    event.timestamp = 1000;
    event.absolute = {200, 200};
    event.relative = {200, 200};
    event.type = BUTTON_PRESS_EVENT;
    view->onKeyPressEvent(key(GDK_KEY_space));
    mouse.press(event);
    event.type = MOTION_EVENT;
    event.absolute.y -= 40;
    event.relative.y -= 40;
    event.timestamp += 20;
    mouse.move(event);
    // Real input returns to GTK's main loop before the input handler is destroyed.
    while (g_main_context_iteration(nullptr, false)) {}
    view->onKeyReleaseEvent(key(GDK_KEY_space));
    event.type = BUTTON_RELEASE_EVENT;
    mouse.release(event);
    EXPECT_TRUE(page->getSelectedLayer()->getElementsView().size() == 0);
    EXPECT_EQ(control->getToolHandler()->getToolType(), TOOL_PEN);
    EXPECT_FALSE(view->isSpacePanHeld());
}

TEST_F(DrawingInteractionTest, shiftClickInkTakesPrecedenceOverOptionalTapSelection) {
    auto* view = window->getXournal();
    InjectedMouse mouse(GTK_XOURNAL(view->getWidget())->input);
    auto* pointer = gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(view->getWidget())));
    const auto pagePosition = view->getViewFor(0)->getPixelPosition();
    InputEvent event;
    event.device = pointer;
    event.deviceClass = INPUT_DEVICE_MOUSE;
    event.deviceId = DeviceId(pointer);
    event.button = 1;
    event.timestamp = 1000;
    event.absolute = {100, 100};
    event.relative = {double(pagePosition.x + 100), double(pagePosition.y + 100)};
    event.type = BUTTON_PRESS_EVENT;
    mouse.press(event);
    event.type = BUTTON_RELEASE_EVENT;
    event.timestamp += 20;
    mouse.release(event);
    ASSERT_EQ(page->getSelectedLayer()->getElementsView().size(), 1);
    control->getSettings()->setStrokeFilterEnabled(true);
    event.state = GDK_SHIFT_MASK;
    event.absolute = {150, 130};
    event.relative = {double(pagePosition.x + 150), double(pagePosition.y + 130)};
    event.timestamp += 1000;
    event.type = BUTTON_PRESS_EVENT;
    mouse.press(event);
    event.type = BUTTON_RELEASE_EVENT;
    event.timestamp += 20;
    mouse.release(event);
    EXPECT_EQ(page->getSelectedLayer()->getElementsView().size(), 2);
}

TEST_F(DrawingInteractionTest, pdfScrollZoomAndInkStress) {
    gchar* filename = nullptr;
    const int fd = g_file_open_tmp("xopp-interaction-XXXXXX.pdf", &filename, nullptr);
    ASSERT_GE(fd, 0);
    g_close(fd, nullptr);
    auto* surface = cairo_pdf_surface_create(filename, 595, 842);
    auto* cr = cairo_create(surface);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 10);
    for (int p = 0; p < 30; ++p) {
        for (int line = 0; line < 60; ++line) {
            cairo_move_to(cr, 40, 40 + 12 * line);
            cairo_show_text(cr, "Dense lecture PDF: selection, annotation, scrolling and rendering.");
        }
        cairo_show_page(cr);
    }
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    const auto loaded = std::make_shared<bool>(false);  // for a late callback
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(fs::path(filename), false, 0,
                                                                         [loaded](bool ok) { *loaded = ok; });
    ASSERT_TRUE(*loaded);
    auto* view = window->getXournal();
    std::vector<double> pageReadyMs;
    for (size_t p: {0U, 15U, 29U, 5U, 20U, 0U}) {
        const auto start = g_get_monotonic_time();
        view->scrollTo(p);
        const auto deadline = start + 5 * G_TIME_SPAN_SECOND;
        auto* target = view->getViewFor(p);
        while (!target->hasBuffer() && g_get_monotonic_time() < deadline) {
            while (g_main_context_iteration(nullptr, false)) {}
            g_usleep(1000);
        }
        ASSERT_TRUE(target->hasBuffer());
        pageReadyMs.push_back(double(g_get_monotonic_time() - start) / 1000);
    }
    auto* zoom = control->getZoomControl();
    control->getScheduler()->beginZoomGesture();
    zoom->startZoomSequence({200, 200});
    for (int i = 1; i <= 10; ++i) {
        zoom->zoomSequenceChange(1.0 + 0.05 * i, true, {2, 1});
    }
    zoom->endZoomSequence();
    control->getScheduler()->endZoomGesture();
    control->getToolController().selectTool(TOOL_PEN);
    control->getToolHandler()->setDrawingType(DRAWING_TYPE_DEFAULT);
    auto* pageView = view->getViewFor(view->getCurrentPage());
    const double currentZoom = view->getZoom();
    auto press = pos(100 * currentZoom, 100 * currentZoom);
    pageView->onButtonPressEvent(press);
    double maximumDispatchUs = 0;
    for (int i = 1; i <= 200; ++i) {
        auto sample = pos((100 + i) * currentZoom, (100 + 5 * std::sin(i * 0.1)) * currentZoom);
        const auto start = g_get_monotonic_time();
        pageView->onMotionNotifyEvent(sample);
        maximumDispatchUs = std::max(maximumDispatchUs, double(g_get_monotonic_time() - start));
        if (i % 20 == 0) {
            while (g_main_context_iteration(nullptr, false)) {}
        }
    }
    pageView->onButtonReleaseEvent(pos(300 * currentZoom, 100 * currentZoom));
    EXPECT_EQ(pageView->getPage()->getSelectedLayer()->getElementsView().size(), 1);
    std::sort(pageReadyMs.begin(), pageReadyMs.end());
    std::cout << "XOPP_INTERACTION_RESULT {\"pages\":30,\"page_ready_median_ms\":" << pageReadyMs[3]
              << ",\"page_ready_max_ms\":" << pageReadyMs.back() << ",\"pen_dispatch_max_us\":" << maximumDispatchUs
              << "}\n";
    g_unlink(filename);
    g_free(filename);
}

TEST_F(DrawingInteractionTest, pdfTextCanBeHighlightedInAChosenColorWithoutLeavingSmartSelect) {
    const auto loaded = std::make_shared<bool>(false);  // for a late callback
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(
            fs::path(GET_TESTFILE(u8"packaged_xopp/pdfBackground/old.xopp.bg.pdf")), false, 0,
            [loaded](bool ok) { *loaded = ok; });
    ASSERT_TRUE(*loaded);
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    const auto penColor = control->getToolHandler()->getTool(TOOL_PEN).getColor();
    auto* toolbox = window->getPdfToolbox();
    toolbox->newSelection(55, 60);
    auto* selected = toolbox->getSelection();
    selected->setToolType(TOOL_SELECT_PDF_TEXT_LINEAR);
    selected->currentPos(250, 80, XojPdfPageSelectionStyle::Linear);
    ASSERT_TRUE(selected->finalizeSelectionAndRepaint(XojPdfPageSelectionStyle::Linear));
    toolbox->show(200, 200);
    toolbox->pickHighlightColor(Color(255, 0, 255));
    EXPECT_FALSE(toolbox->hasSelection());
    const auto elements = control->getCurrentPage()->getSelectedLayer()->getElementsView();
    ASSERT_GT(elements.size(), 0);
    EXPECT_EQ(elements.front()->getColor(), Color(255, 0, 255));
    EXPECT_EQ(control->getToolHandler()->getToolType(), TOOL_SMART_SELECT);
    EXPECT_EQ(control->getToolHandler()->getTool(TOOL_PEN).getColor(), penColor);
    control->getUndoRedoHandler()->undo();
    EXPECT_EQ(control->getCurrentPage()->getSelectedLayer()->getElementsView().size(), 0);
}

TEST_F(DrawingInteractionTest, presetColorHighlightsPdfTextInOneClickAndSupportsUndo) {
    const auto loaded = std::make_shared<bool>(false);  // for a late callback
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(
            fs::path(GET_TESTFILE(u8"packaged_xopp/pdfBackground/old.xopp.bg.pdf")), false, 0,
            [loaded](bool ok) { *loaded = ok; });
    ASSERT_TRUE(*loaded);
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    const auto penColor = control->getToolHandler()->getTool(TOOL_PEN).getColor();
    auto* toolbox = window->getPdfToolbox();
    toolbox->newSelection(55, 60);
    auto* selected = toolbox->getSelection();
    selected->setToolType(TOOL_SELECT_PDF_TEXT_LINEAR);
    selected->currentPos(250, 80, XojPdfPageSelectionStyle::Linear);
    ASSERT_TRUE(selected->finalizeSelectionAndRepaint(XojPdfPageSelectionStyle::Linear));
    toolbox->show(200, 200);
    ASSERT_TRUE(gtk_widget_get_visible(window->get("pdfTbTextActions")));
    g_signal_emit_by_name(window->get("pdfTbPresetBlue"), "clicked");
    EXPECT_FALSE(toolbox->hasSelection());
    const auto elements = control->getCurrentPage()->getSelectedLayer()->getElementsView();
    ASSERT_GT(elements.size(), 0);
    EXPECT_EQ(elements.front()->getColor(), Color(116, 192, 252));
    EXPECT_EQ(control->getToolHandler()->getToolType(), TOOL_SMART_SELECT);
    EXPECT_EQ(control->getToolHandler()->getTool(TOOL_PEN).getColor(), penColor);
    control->getUndoRedoHandler()->undo();
    EXPECT_EQ(control->getCurrentPage()->getSelectedLayer()->getElementsView().size(), 0);
}

}  // namespace

TEST_F(DrawingInteractionTest, shapeStyleEditResizesTheSelectionFrame) {
    control->getToolController().selectTool(TOOL_SELECT_RECT);
    auto* view = window->getXournal();
    auto* pageView = view->getViewFor(0);
    auto line = Shape::makeLinear(ShapeKind::Line, {{100, 100}, {200, 100}}, Color(0xff000000U), ShapeStyle{});
    Shape* shape = line.get();
    auto selection = xoj::test::selectNew(control.get(), page, page->getSelectedLayer(), pageView, std::move(line));
    view->setSelection(selection.release());
    ASSERT_NE(view->getSelection(), nullptr);

    int notifications = 0;
    auto* controller = control->getStyleBarController();
    ASSERT_NE(controller, nullptr);
    controller->setStateListener([&] { notifications++; });
    struct ListenerReset {
        xoj::stylebar::StyleBarController* ctrl;
        ~ListenerReset() {
            if (ctrl) {
                ctrl->setStateListener({});
            }
        }
    } resetListener{controller};

    xoj::stylebar::StyleEdit edit;
    edit.endHead = ArrowHead::Arrow;
    edit.width = 6.0;
    controller->apply(edit);

    // The selection was rebuilt around the shape, whose new bounds fit in the frame
    EditSelection* sel = view->getSelection();
    ASSERT_NE(sel, nullptr);
    const auto frame = sel->getRect();
    const auto box = shape->getBoundingBox();
    EXPECT_LE(frame.x, box.x);
    EXPECT_LE(frame.y, box.y);
    EXPECT_GE(frame.x + frame.width, box.x + box.width);
    EXPECT_GE(frame.y + frame.height, box.y + box.height);
    EXPECT_EQ(notifications, 1);

    // One undo step for the edit, which brings the frame back around the old shape
    EXPECT_TRUE(control->getUndoRedoHandler()->canUndo());
    control->getUndoRedoHandler()->undo();
    EXPECT_EQ(shape->getStyle().endHead, ArrowHead::None);
    control->clearSelection();
}

TEST_F(DrawingInteractionTest, shapeStyleEditKeepsTheSelectionOnItsOwnPage) {
    control->getToolController().selectTool(TOOL_SELECT_RECT);
    control->getActionDatabase()->fireActivateAction(Action::NEW_PAGE_AFTER);
    auto* view = window->getXournal();
    auto doc = control->getDocument();
    PageRef pageA = doc->getPage(0);
    PageRef pageB = doc->getPage(1);
    ASSERT_TRUE(pageA);
    ASSERT_TRUE(pageB);
    auto* viewA = view->getViewFor(0);
    ASSERT_NE(viewA, nullptr);

    auto line = Shape::makeLinear(ShapeKind::Line, {{100, 100}, {200, 100}}, Color(0xff000000U), ShapeStyle{});
    Shape* shape = line.get();
    auto selection = xoj::test::selectNew(control.get(), pageA, pageA->getSelectedLayer(), viewA, std::move(line));
    view->setSelection(selection.release());

    // The current page follows the scrolling: page B is current while page A holds the selection
    control->firePageSelected(1);
    ASSERT_EQ(control->getCurrentPageNo(), 1u);

    auto expectSelectionOnPageA = [&](const char* step) {
        SCOPED_TRACE(step);
        EditSelection* sel = view->getSelection();
        ASSERT_NE(sel, nullptr);
        EXPECT_EQ(sel->getSourcePage(), pageA);
        EXPECT_EQ(sel->getView()->getPage(), pageA);
        EXPECT_EQ(sel->getSourceLayer(), pageA->getSelectedLayer());
    };
    auto expectShapeOnPageA = [&](const char* step) {
        SCOPED_TRACE(step);
        control->clearSelection();
        std::lock_guard lock(*doc);
        ASSERT_EQ(pageA->getSelectedLayer()->getElements().size(), 1u);
        EXPECT_EQ(pageA->getSelectedLayer()->getElements()[0].get(), shape);
        EXPECT_TRUE(pageB->getSelectedLayer()->getElements().empty());
    };

    xoj::stylebar::StyleEdit edit;
    edit.endHead = ArrowHead::Arrow;
    edit.width = 6.0;
    control->getStyleBarController()->apply(edit);
    expectSelectionOnPageA("edit");
    EXPECT_EQ(shape->getStyle().endHead, ArrowHead::Arrow);

    UndoRedoController::undo(control.get());
    expectSelectionOnPageA("undo");
    EXPECT_EQ(shape->getStyle().endHead, ArrowHead::None);

    UndoRedoController::redo(control.get());
    expectSelectionOnPageA("redo");
    EXPECT_EQ(shape->getStyle().endHead, ArrowHead::Arrow);

    expectShapeOnPageA("finalised");
}

namespace {
GtkWidget* firstOfType(GtkWidget* root, GType type) {
    if (!root) {
        return nullptr;
    }
    if (G_TYPE_CHECK_INSTANCE_TYPE(root, type)) {
        return root;
    }
    for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
        if (GtkWidget* found = firstOfType(c, type)) {
            return found;
        }
    }
    return nullptr;
}
}  // namespace

TEST_F(DrawingInteractionTest, shapeStyleRowKeepsTheKeyboardFocusAcrossEdits) {
    control->getToolController().selectTool(TOOL_SELECT_RECT);
    auto* view = window->getXournal();
    auto rect = Shape::makeClosed(ShapeKind::Rectangle, xoj::shape::Frame{{150, 130}, 100, 60, 0}, Color(0xff000000U),
                                  ShapeStyle{});
    Shape* shape = rect.get();
    auto selection =
            xoj::test::selectNew(control.get(), page, page->getSelectedLayer(), view->getViewFor(0), std::move(rect));
    view->setSelection(selection.release());
    auto pump = [](int ms) {
        const gint64 end = g_get_monotonic_time() + ms * 1000;
        do {
            while (g_main_context_iteration(nullptr, false)) {}
            g_usleep(5000);
        } while (g_get_monotonic_time() < end);
    };
    pump(100);
    auto* bar = window->getStyleBar();
    ASSERT_NE(bar, nullptr);
    GtkWindow* win = GTK_WINDOW(window->getWindow());

    // A step of the opacity slider (as an arrow key does) is applied, and the slider keeps the keyboard for the next
    auto* opacity =
            GTK_MENU_BUTTON(firstOfType(bar->groupWidget(xoj::stylebar::StyleGroup::Opacity), GTK_TYPE_MENU_BUTTON));
    ASSERT_NE(opacity, nullptr);
    gtk_menu_button_popup(opacity);
    pump(100);
    GtkWidget* slider = firstOfType(GTK_WIDGET(gtk_menu_button_get_popover(opacity)), GTK_TYPE_RANGE);
    ASSERT_NE(slider, nullptr);
    gtk_widget_grab_focus(slider);
    ASSERT_EQ(gtk_window_get_focus(win), slider);
    gtk_range_set_value(GTK_RANGE(slider), 90);
    pump(50);
    EXPECT_DOUBLE_EQ(shape->getStyle().opacity, 0.9);
    EXPECT_EQ(gtk_window_get_focus(win), slider);
    gtk_range_set_value(GTK_RANGE(slider), 80);
    pump(50);
    EXPECT_DOUBLE_EQ(shape->getStyle().opacity, 0.8);
    EXPECT_EQ(gtk_window_get_focus(win), slider);
    gtk_popover_popdown(gtk_menu_button_get_popover(opacity));
    pump(50);

    // A toggle activated from the keyboard keeps it too
    GtkWidget* thin = firstOfType(bar->groupWidget(xoj::stylebar::StyleGroup::Width), GTK_TYPE_TOGGLE_BUTTON);
    ASSERT_NE(thin, nullptr);
    gtk_widget_grab_focus(thin);
    ASSERT_EQ(gtk_window_get_focus(win), thin);
    const double before = shape->getStyle().width;
    gtk_widget_activate(thin);
    // a button's keyboard activation clicks after its press animation
    xoj::test::waitFor([&] { return shape->getStyle().width != before; });
    EXPECT_NE(shape->getStyle().width, before);
    EXPECT_EQ(gtk_window_get_focus(win), thin);
    control->clearSelection();
}

namespace {
void pumpMain(int ms) {
    const gint64 end = g_get_monotonic_time() + ms * 1000;
    do {
        while (g_main_context_iteration(nullptr, false)) {}
        g_usleep(5000);
    } while (g_get_monotonic_time() < end);
}
}  // namespace

TEST_F(DrawingInteractionTest, shapeStyleRowHandsTheFocusToTheCanvasWhenItHides) {
    control->getToolController().selectTool(TOOL_SELECT_RECT);
    auto* view = window->getXournal();
    auto rect = Shape::makeClosed(ShapeKind::Rectangle, xoj::shape::Frame{{150, 130}, 100, 60, 0}, Color(0xff000000U),
                                  ShapeStyle{});
    auto selection =
            xoj::test::selectNew(control.get(), page, page->getSelectedLayer(), view->getViewFor(0), std::move(rect));
    view->setSelection(selection.release());
    pumpMain(100);
    auto* bar = window->getStyleBar();
    ASSERT_NE(bar, nullptr);
    GtkWindow* win = GTK_WINDOW(window->getWindow());
    GtkWidget* revealer = window->get("styleBarRevealer");
    ASSERT_TRUE(gtk_revealer_get_reveal_child(GTK_REVEALER(revealer)));

    // The keyboard is on the row's Opacity button (where a popover leaves it), then the selection goes away
    auto* opacity =
            GTK_MENU_BUTTON(firstOfType(bar->groupWidget(xoj::stylebar::StyleGroup::Opacity), GTK_TYPE_MENU_BUTTON));
    ASSERT_NE(opacity, nullptr);
    gtk_widget_grab_focus(GTK_WIDGET(opacity));
    // The focus is on the toggle inside the menu button
    GtkWidget* focused = gtk_window_get_focus(win);
    ASSERT_NE(focused, nullptr);
    ASSERT_TRUE(gtk_widget_is_ancestor(focused, GTK_WIDGET(opacity)));

    // Delete: the selection (and the row's reason to show) goes away without anything moving the focus
    control->deleteSelection();
    // Straight away: GTK would move the keyboard on its own some time later, once the hidden widget lost it
    EXPECT_FALSE(gtk_revealer_get_reveal_child(GTK_REVEALER(revealer)));
    EXPECT_EQ(gtk_window_get_focus(win), view->getWidget());
}

TEST_F(DrawingInteractionTest, shapeStyleRowHandsTheFocusToTheCanvasFromAnOpenPopover) {
    control->getToolController().selectTool(TOOL_SELECT_RECT);
    auto* view = window->getXournal();
    auto rect = Shape::makeClosed(ShapeKind::Rectangle, xoj::shape::Frame{{150, 130}, 100, 60, 0}, Color(0xff000000U),
                                  ShapeStyle{});
    auto selection =
            xoj::test::selectNew(control.get(), page, page->getSelectedLayer(), view->getViewFor(0), std::move(rect));
    view->setSelection(selection.release());
    pumpMain(100);
    auto* bar = window->getStyleBar();
    ASSERT_NE(bar, nullptr);
    GtkWindow* win = GTK_WINDOW(window->getWindow());

    auto* opacity =
            GTK_MENU_BUTTON(firstOfType(bar->groupWidget(xoj::stylebar::StyleGroup::Opacity), GTK_TYPE_MENU_BUTTON));
    ASSERT_NE(opacity, nullptr);
    gtk_menu_button_popup(opacity);
    pumpMain(100);
    GtkWidget* slider = firstOfType(GTK_WIDGET(gtk_menu_button_get_popover(opacity)), GTK_TYPE_RANGE);
    ASSERT_NE(slider, nullptr);
    gtk_widget_grab_focus(slider);
    ASSERT_EQ(gtk_window_get_focus(win), slider);

    control->deleteSelection();
    EXPECT_EQ(gtk_window_get_focus(win), view->getWidget());
}

TEST_F(DrawingInteractionTest, shapeStyleRowStaysWhileAGestureSwitchesTheActiveTool) {
    control->getToolController().selectTool(TOOL_SHAPE);
    pumpMain(100);
    GtkWidget* revealer = window->get("styleBarRevealer");
    ASSERT_TRUE(gtk_revealer_get_reveal_child(GTK_REVEALER(revealer)));
    auto* tools = control->getToolHandler();

    // A middle-drag pan, then the eraser tip, then the release
    tools->pointActiveToolToToolType(TOOL_HAND);
    tools->fireToolChanged();
    EXPECT_TRUE(gtk_revealer_get_reveal_child(GTK_REVEALER(revealer)));
    EXPECT_TRUE(gtk_widget_get_visible(revealer));
    tools->pointActiveToolToToolType(TOOL_ERASER);
    tools->fireToolChanged();
    EXPECT_TRUE(gtk_revealer_get_reveal_child(GTK_REVEALER(revealer)));
    tools->pointActiveToolToToolbarTool();
    tools->fireToolChanged();
    EXPECT_TRUE(gtk_revealer_get_reveal_child(GTK_REVEALER(revealer)));
    EXPECT_TRUE(gtk_widget_get_visible(revealer));
}

TEST_F(DrawingInteractionTest, shapeStyleRowHandsTheFocusToTheCanvasWhenTheToolChanges) {
    control->getToolController().selectTool(TOOL_SHAPE);
    pumpMain(100);
    auto* bar = window->getStyleBar();
    ASSERT_NE(bar, nullptr);
    GtkWindow* win = GTK_WINDOW(window->getWindow());
    GtkWidget* revealer = window->get("styleBarRevealer");
    ASSERT_TRUE(gtk_revealer_get_reveal_child(GTK_REVEALER(revealer)));

    auto* opacity =
            GTK_MENU_BUTTON(firstOfType(bar->groupWidget(xoj::stylebar::StyleGroup::Opacity), GTK_TYPE_MENU_BUTTON));
    ASSERT_NE(opacity, nullptr);
    gtk_widget_grab_focus(GTK_WIDGET(opacity));
    GtkWidget* focused = gtk_window_get_focus(win);
    ASSERT_NE(focused, nullptr);
    ASSERT_TRUE(gtk_widget_is_ancestor(focused, GTK_WIDGET(opacity)));

    // Only the state changes: nothing else moves the keyboard (switch to a tool without a style bar)
    control->getToolHandler()->selectTool(TOOL_LASER_POINTER_PEN);
    control->getStyleBarController()->notifyChanged();
    // Straight away: GTK would move the keyboard on its own some time later, once the hidden widget lost it
    EXPECT_FALSE(gtk_revealer_get_reveal_child(GTK_REVEALER(revealer)));
    EXPECT_EQ(gtk_window_get_focus(win), window->getXournal()->getWidget());
}

TEST_F(DrawingInteractionTest, styleBarIsCompactCenteredOverlayWithoutShiftingFloatingPalette) {
    GtkWidget* revealer = window->get("styleBarRevealer");
    GtkWidget* slot = window->get("styleBarSlot");
    GtkWidget* canvasOverlay = window->get("canvasOverlay");
    GtkWidget* floatingPalette = window->get("floatingPalette");
    ASSERT_NE(revealer, nullptr);
    ASSERT_NE(slot, nullptr);
    ASSERT_NE(canvasOverlay, nullptr);
    ASSERT_NE(floatingPalette, nullptr);

    EXPECT_EQ(gtk_widget_get_parent(revealer), canvasOverlay);
    EXPECT_EQ(gtk_widget_get_halign(revealer), GTK_ALIGN_CENTER);
    EXPECT_EQ(gtk_widget_get_valign(revealer), GTK_ALIGN_START);

    const int marginBottomHidden = gtk_widget_get_margin_bottom(floatingPalette);
    const int winWidth = gtk_widget_get_width(window->getWindow());

    control->getToolController().selectTool(TOOL_SHAPE);
    xoj::test::waitFor([&] { return gtk_revealer_get_child_revealed(GTK_REVEALER(revealer)); });
    EXPECT_TRUE(gtk_revealer_get_reveal_child(GTK_REVEALER(revealer)));
    EXPECT_TRUE(gtk_widget_get_can_target(revealer));
    EXPECT_EQ(gtk_widget_get_margin_bottom(floatingPalette), marginBottomHidden);

    int natWidth = 0;
    gtk_widget_measure(slot, GTK_ORIENTATION_HORIZONTAL, -1, nullptr, &natWidth, nullptr, nullptr);
    EXPECT_GT(natWidth, 0);

    control->getToolController().selectTool(TOOL_LATEX);
    pumpMain(260);
    int latexNatWidth = 0;
    gtk_widget_measure(slot, GTK_ORIENTATION_HORIZONTAL, -1, nullptr, &latexNatWidth, nullptr, nullptr);
    EXPECT_GT(latexNatWidth, 0);
    if (winWidth > 0) {
        EXPECT_LT(latexNatWidth, winWidth);
    }

    control->getToolHandler()->selectTool(TOOL_LASER_POINTER_PEN);
    control->getStyleBarController()->notifyChanged();
    EXPECT_FALSE(gtk_revealer_get_reveal_child(GTK_REVEALER(revealer)));
    EXPECT_FALSE(gtk_widget_get_can_target(revealer));
    EXPECT_EQ(gtk_widget_get_margin_bottom(floatingPalette), marginBottomHidden);
    xoj::test::waitFor([&] { return !gtk_widget_get_visible(revealer); });
    EXPECT_FALSE(gtk_widget_get_visible(revealer));
}

TEST_F(DrawingInteractionTest, clearSelectionGivesTheFocusBackToTheCanvasUnlessToldOtherwise) {
    control->getToolController().selectTool(TOOL_SELECT_RECT);
    auto* view = window->getXournal();
    GtkWindow* win = GTK_WINDOW(window->getWindow());
    GtkWidget* menuButton = window->get("primaryMenuButton");
    ASSERT_NE(menuButton, nullptr);

    auto select = [&]() {
        auto rect = Shape::makeClosed(ShapeKind::Rectangle, xoj::shape::Frame{{150, 130}, 100, 60, 0},
                                      Color(0xff000000U), ShapeStyle{});
        auto selection = xoj::test::selectNew(control.get(), page, page->getSelectedLayer(), view->getViewFor(0),
                                              std::move(rect));
        view->setSelection(selection.release());
        pumpMain(50);
    };

    // Code rebuilding the selection while the user works elsewhere leaves the keyboard alone
    select();
    gtk_widget_grab_focus(menuButton);
    GtkWidget* focused = gtk_window_get_focus(win);
    ASSERT_NE(focused, nullptr);
    ASSERT_NE(focused, view->getWidget());
    control->clearSelection(true);
    EXPECT_EQ(gtk_window_get_focus(win), focused);

    // The default is what every other caller always had: the canvas gets the keyboard
    select();
    gtk_widget_grab_focus(menuButton);
    ASSERT_NE(gtk_window_get_focus(win), view->getWidget());
    control->clearSelection();
    EXPECT_EQ(gtk_window_get_focus(win), view->getWidget());
}

TEST_F(DrawingInteractionTest, penAndHighlighterMouseHoverUseScaledDotCursor) {
    auto* view = window->getXournal();
    auto* cursor = view->getCursor();
    auto* settings = control->getSettings();
    settings->setStylusCursorType(STYLUS_CURSOR_DOT);
    settings->setHighlightPosition(false);

    cursor->setInputDeviceClass(INPUT_DEVICE_MOUSE);
    cursor->setMouseDown(false);
    cursor->setInsidePage(true);

    for (const ToolType tool: {TOOL_PEN, TOOL_HIGHLIGHTER}) {
        SCOPED_TRACE(int(tool));
        control->getToolController().selectTool(tool);
        control->getToolHandler()->setSize(TOOL_SIZE_MEDIUM);
        control->getZoomControl()->setZoomFitMode(false);
        control->getZoomControl()->setZoom(1.0);
        cursor->updateCursor();

        GdkCursor* c1 = gtk_widget_get_cursor(view->getWidget());
        ASSERT_NE(c1, nullptr);
        GdkTexture* t1 = gdk_cursor_get_texture(c1);
        ASSERT_NE(t1, nullptr);
        const int w1 = gdk_texture_get_width(t1);

        control->getToolHandler()->setSize(TOOL_SIZE_VERY_THICK);
        control->getZoomControl()->setZoom(2.0);
        cursor->updateCursor();

        GdkCursor* c2 = gtk_widget_get_cursor(view->getWidget());
        ASSERT_NE(c2, nullptr);
        GdkTexture* t2 = gdk_cursor_get_texture(c2);
        ASSERT_NE(t2, nullptr);
        EXPECT_GT(gdk_texture_get_width(t2), w1);

        cursor->setInsidePage(false);
        GdkCursor* out = gtk_widget_get_cursor(view->getWidget());
        ASSERT_NE(out, nullptr);
        EXPECT_EQ(gdk_cursor_get_texture(out), nullptr);
        EXPECT_STREQ(gdk_cursor_get_name(out), "default");
        cursor->setInsidePage(true);
    }

    for (const ToolType tool: {TOOL_PEN, TOOL_HIGHLIGHTER}) {
        SCOPED_TRACE(int(tool));
        // STYLUS_CURSOR_ARROW keeps the standard pointer.
        control->getToolController().selectTool(tool);
        settings->setStylusCursorType(STYLUS_CURSOR_ARROW);
        cursor->setInputDeviceClass(INPUT_DEVICE_MOUSE);
        cursor->updateCursor();
        GdkCursor* arrow = gtk_widget_get_cursor(view->getWidget());
        ASSERT_NE(arrow, nullptr);
        EXPECT_EQ(gdk_cursor_get_texture(arrow), nullptr);
        EXPECT_STREQ(gdk_cursor_get_name(arrow), "default");

        // STYLUS_CURSOR_NONE hides the stylus cursor but keeps the pointer visible for mouse users.
        settings->setStylusCursorType(STYLUS_CURSOR_NONE);
        cursor->setInputDeviceClass(INPUT_DEVICE_MOUSE);
        cursor->updateCursor();
        GdkCursor* mouseNone = gtk_widget_get_cursor(view->getWidget());
        ASSERT_NE(mouseNone, nullptr);
        EXPECT_STREQ(gdk_cursor_get_name(mouseNone), "default");

        cursor->setInputDeviceClass(INPUT_DEVICE_PEN);
        cursor->updateCursor();
        GdkCursor* stylusNone = gtk_widget_get_cursor(view->getWidget());
        ASSERT_NE(stylusNone, nullptr);
        EXPECT_STREQ(gdk_cursor_get_name(stylusNone), "none");
    }
}
