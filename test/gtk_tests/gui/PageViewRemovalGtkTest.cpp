/*
 * Xournal++
 *
 * A page view destroyed while an input gesture runs on it: the gesture ends there.
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>
#include <vector>

#include <adwaita.h>
#include <cairo-pdf.h>
#include <config-test.h>
#include <glib/gstdio.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/ToolHandler.h"
#include "control/UndoRedoController.h"
#include "control/actions/ActionDatabase.h"
#include "control/files/DocumentOpener.h"
#include "control/jobs/XournalScheduler.h"
#include "control/pages/PageController.h"
#include "control/settings/Settings.h"
#include "control/tools/EditSelection.h"
#include "control/tools/PdfElemSelection.h"
#include "control/toolstyle/ToolController.h"  // for ToolController
#include "control/zoom/ZoomControl.h"
#include "gui/GladeSearchpath.h"
#include "gui/Layout.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/PdfFloatingToolbox.h"
#include "gui/XournalView.h"
#include "gui/XournalppCursor.h"
#include "gui/inputdevices/InputContext.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/widgets/XournalWidget.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/Shape.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "undo/UndoRedoHandler.h"
#include "util/Point.h"

#include "DocumentEdit.h"
#include "filesystem.h"

namespace {

using P = xoj::util::Point<double>;

enum class Device { Mouse, Stylus, Touch };
enum class Gesture {
    Pen,
    Eraser,
    DeleteEraser,
    RectSelect,
    Text,
    Shape,
    EndpointHandle,
    LaserPointer,
    PdfText,
    SmartSelect,
    VerticalSpace,
    Spline,
    Hand,
};
/// How the view under the gesture goes away
enum class Removal { UndoInsert, DeletePage, DocumentChanged };

struct Case {
    Device device;
    Gesture gesture;
    Removal removal;
};

const char* name(Device d) {
    static constexpr const char* NAMES[] = {"Mouse", "Stylus", "Touch"};
    return NAMES[static_cast<int>(d)];
}
const char* name(Gesture g) {
    static constexpr const char* NAMES[] = {
            "Pen",          "Eraser",  "DeleteEraser", "RectSelect",    "Text",   "Shape", "EndpointDrag",
            "LaserPointer", "PdfText", "SmartSelect",  "VerticalSpace", "Spline", "Hand"};
    return NAMES[static_cast<int>(g)];
}
const char* name(Removal r) {
    static constexpr const char* NAMES[] = {"UndoInsert", "DeletePage", "DocumentChanged"};
    return NAMES[static_cast<int>(r)];
}
std::string caseName(const ::testing::TestParamInfo<Case>& info) {
    return std::string(name(info.param.gesture)) + name(info.param.device) + name(info.param.removal);
}

void pump(int ms = 0) {
    const gint64 end = g_get_monotonic_time() + ms * 1000;
    do {
        while (g_main_context_iteration(nullptr, false)) {}
    } while (g_get_monotonic_time() < end);
}

class PageViewRemoval: public ::testing::TestWithParam<Case> {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.PageViewRemoval.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));
        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        auto* settings = control->getSettings();
        settings->setAutosaveEnabled(false);
        settings->setDrawDirModsEnabled(false);
        settings->setSnapGrid(false);
        settings->setSnapRotation(false);
        settings->setStrokeFilterEnabled(false);
        settings->setTouchDrawingEnabled(true);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);

        pdfPath = fs::path(g_get_tmp_dir()) / ("xoj-view-removal-" + std::to_string(getpid()) + ".pdf");
        cairo_surface_t* pdf = cairo_pdf_surface_create(pdfPath.string().c_str(), 595, 842);
        cairo_t* cr = cairo_create(pdf);
        cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 20);
        for (double y = 100; y < 400; y += 25) {
            cairo_move_to(cr, 60, y);
            cairo_show_text(cr, "Selectable text on every line of the page");
        }
        cairo_destroy(cr);
        cairo_surface_destroy(pdf);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(pdfPath, false, -1, [](bool) {});

        window->show(nullptr);
        pump(50);
        control->getZoomControl()->setZoomFitMode(false);
        control->getZoomControl()->setZoom(1.0);
        control->getScheduler()->start();
        view = window->getXournal();
        input = GTK_XOURNAL(view->getWidget())->input;
        device = gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(view->getWidget())));
        ASSERT_EQ(control->getDocument()->getPageCount(), 1U);
    }

    void TearDown() override {
        if (control) {
            view->endTextAllPages();
            control->clearSelection();
            control->getScheduler()->stop();
            pump();
        }
        window.reset();
        pump();
        control.reset();
        if (app) {
            g_object_unref(app);
        }
        pump();
        if (!pdfPath.empty()) {
            g_remove(pdfPath.string().c_str());
        }
    }

    /// Page 2, a copy of page 1 (Ctrl+D) with a stroke and a line, scrolled into view
    void addSecondPage() {
        PageRef first = control->getDocument()->getPage(0);
        auto stroke = std::make_unique<Stroke>();
        stroke->setWidth(4);
        stroke->addPoint(Point(60, 150));
        stroke->addPoint(Point(400, 150));
        xoj::test::editDocument(*control, [&](const DocumentWrite& write) {
            first->getSelectedLayer()->addElement(write, std::move(stroke));
            first->getSelectedLayer()->addElement(write, Shape::makeLinear(ShapeKind::Line, {P{100, 300}, P{300, 300}},
                                                                           Color(0x000000ffU), ShapeStyle{}));
        });
        control->getPageController().duplicatePages(control->getPageController().selectedPages());
        ASSERT_EQ(control->getDocument()->getPageCount(), 2U);
        page = control->getDocument()->getPage(1);
        view->scrollTo(1);
        for (int i = 0; i < 100 && !onScreen(1); ++i) {
            pump(20);
        }
        ASSERT_TRUE(onScreen(1));
    }

    bool onScreen(size_t n) const {
        auto* pv = view->getViewFor(n);
        if (!pv || pv->getDisplayWidth() <= 0) {
            return false;
        }
        const auto p = pv->getPixelPosition();
        return view->getLayout()->getPageViewAt(p.x + 100, p.y + 150) == pv;
    }

    void send(InputEventType type, size_t pageNo, P at, guint button) {
        auto* pv = view->getViewFor(pageNo);
        const auto origin = pv->getPixelPosition();
        sendAt(type, P{origin.x + at.x, origin.y + at.y}, button);
    }

    void sendAt(InputEventType type, P layoutPos, guint button) {
        InputEvent e;
        e.type = type;
        e.device = device;
        e.deviceId = DeviceId(device);
        e.timestamp = time += 20;
        e.relative = layoutPos;
        e.absolute = layoutPos;
        e.button = button;
        e.deviceName = "test device";
        e.state = type == MOTION_EVENT && buttonDown ? GDK_BUTTON1_MASK : GdkModifierType(0);
        switch (GetParam().device) {
            case Device::Mouse:
                e.deviceClass = INPUT_DEVICE_MOUSE;
                input->dispatchMouseEventForTest(e);
                break;
            case Device::Stylus:
                e.deviceClass = INPUT_DEVICE_PEN;
                input->dispatchStylusEventForTest(e);
                break;
            case Device::Touch:
                e.deviceClass = INPUT_DEVICE_TOUCHSCREEN;
                e.sequence = reinterpret_cast<GdkEventSequence*>(&sequenceTag);
                input->dispatchMouseEventForTest(e);
                break;
        }
    }

    void press(size_t pageNo, P at) {
        send(BUTTON_PRESS_EVENT, pageNo, at, 1);
        buttonDown = true;
    }
    void move(size_t pageNo, P at) { send(MOTION_EVENT, pageNo, at, 0); }
    void release(size_t pageNo, P at) {
        buttonDown = false;
        send(BUTTON_RELEASE_EVENT, pageNo, at, 1);
    }

    /// Starts the gesture on page 2 and leaves the button down
    void startGesture() {
        auto* tools = control->getToolHandler();
        P from{100, 100};
        P to{200, 180};
        switch (GetParam().gesture) {
            case Gesture::Pen:
                control->getToolController().selectTool(TOOL_PEN);
                break;
            case Gesture::Eraser:
            case Gesture::DeleteEraser:
                control->getToolController().selectTool(TOOL_ERASER);
                tools->setEraserType(GetParam().gesture == Gesture::Eraser ? ERASER_TYPE_DEFAULT :
                                                                             ERASER_TYPE_DELETE_STROKE);
                from = {150, 130};
                to = {150, 320};  // across the stroke and the line
                break;
            case Gesture::RectSelect:
                control->getToolController().selectTool(TOOL_SELECT_RECT);
                break;
            case Gesture::Text:
                control->getToolController().selectTool(TOOL_TEXT);
                break;
            case Gesture::Shape:
                control->getToolController().selectTool(TOOL_SHAPE);
                break;
            case Gesture::EndpointHandle: {
                control->getToolController().selectTool(TOOL_SELECT_OBJECT);
                const Element* line = nullptr;
                for (const Element* e: page->getSelectedLayer()->getElementsView()) {
                    if (e->getType() == ELEMENT_SHAPE) {
                        line = e;
                    }
                }
                auto sel = SelectionFactory::createFromElementOnActiveLayer(control.get(), page, view->getViewFor(1),
                                                                            line);
                view->setSelection(sel.release());
                from = {300, 300};
                to = {340, 360};
                break;
            }
            case Gesture::LaserPointer:
                control->getToolController().selectTool(TOOL_LASER_POINTER_PEN);
                break;
            case Gesture::PdfText:
                control->getToolController().selectTool(TOOL_SELECT_PDF_TEXT_LINEAR);
                from = {80, 95};
                to = {300, 145};
                break;
            case Gesture::SmartSelect:
                control->getToolController().selectTool(TOOL_SMART_SELECT);
                from = {450, 450};
                to = {520, 520};
                break;
            case Gesture::VerticalSpace:
                control->getToolController().selectTool(TOOL_VERTICAL_SPACE);
                from = {100, 120};
                to = {100, 220};
                break;
            case Gesture::Spline:
                control->getToolController().selectTool(TOOL_PEN);
                control->getToolController().setToolDrawingType(DRAWING_TYPE_SPLINE);
                break;
            case Gesture::Hand:
                control->getToolController().selectTool(TOOL_HAND);
                break;
        }
        press(1, from);
        move(1, {(from.x + to.x) / 2, (from.y + to.y) / 2});
        move(1, to);
        last = to;
    }

    void removeView() {
        switch (GetParam().removal) {
            case Removal::UndoInsert:
                UndoRedoController::undo(control.get());  // Ctrl+Z
                if (GetParam().gesture == Gesture::VerticalSpace) {
                    // The space made so far was a step of its own, which that took back
                    ASSERT_EQ(control->getDocument()->getPageCount(), 2U);
                    UndoRedoController::undo(control.get());
                }
                ASSERT_EQ(control->getDocument()->getPageCount(), 1U);
                break;
            case Removal::DeletePage:
                control->firePageSelected(1);
                control->getPageController().deletePages(control->getPageController().selectedPages());
                ASSERT_EQ(control->getDocument()->getPageCount(), 1U);
                break;
            case Removal::DocumentChanged:
                control->fireDocumentChanged(DOCUMENT_CHANGE_COMPLETE);
                break;
        }
    }

    /// The elements of a layer as the user sees them
    static std::vector<std::string> snapshot(const PageRef& p) {
        std::vector<std::string> out;
        for (const Element* e: p->getSelectedLayer()->getElementsView()) {
            const auto box = e->getBoundingBox();
            out.push_back(std::to_string(e->getType()) + " " + std::to_string(box.x) + " " + std::to_string(box.y) +
                          " " + std::to_string(box.width) + " " + std::to_string(box.height));
        }
        return out;
    }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
    XournalView* view = nullptr;
    InputContext* input = nullptr;
    GdkDevice* device = nullptr;
    PageRef page;  ///< page 2
    fs::path pdfPath;
    guint32 time = 1000;
    bool buttonDown = false;
    char sequenceTag = 0;
    P last{};
};

TEST_P(PageViewRemoval, gestureEndsWithItsView) {
    ASSERT_NO_FATAL_FAILURE(addSecondPage());
    const auto before = snapshot(page);
    ASSERT_NO_FATAL_FAILURE(startGesture());
    ASSERT_NO_FATAL_FAILURE(removeView());
    pump(20);

    // The rest of the gesture, over the page that is left (where page 2 was is now past the end)
    const bool samePages = GetParam().removal == Removal::DocumentChanged;
    const size_t target = samePages ? 1 : 0;
    view->scrollTo(target);
    for (int i = 0; i < 100 && !onScreen(target); ++i) {
        pump(20);
    }
    const auto remaining = snapshot(control->getDocument()->getPage(target));
    move(target, {120, 120});
    move(target, {220, 200});
    release(target, {220, 200});
    pump(20);

    EXPECT_EQ(snapshot(control->getDocument()->getPage(target)), remaining);
    EXPECT_EQ(view->getSelection(), nullptr);
    EXPECT_EQ(control->getTextEditor(), nullptr);
    EXPECT_FALSE(window->getPdfToolbox()->getSelection() && !window->getPdfToolbox()->getSelection()->isFinalized());
    EXPECT_EQ(snapshot(page), before) << "half a gesture left in the document";

    if (GetParam().removal == Removal::UndoInsert) {
        ASSERT_TRUE(control->getUndoRedoHandler()->canRedo()) << "the gesture disturbed the undo stack";
        EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
    } else if (GetParam().removal == Removal::DocumentChanged) {
        // Only the page duplication
        ASSERT_TRUE(control->getUndoRedoHandler()->canUndo());
        control->getUndoRedoHandler()->undo();
        EXPECT_FALSE(control->getUndoRedoHandler()->canUndo()) << "the gesture left an undo action";
        control->getUndoRedoHandler()->redo();
    }

    // The next press works as usual
    control->getToolController().selectTool(TOOL_PEN);
    control->getToolController().setToolDrawingType(DRAWING_TYPE_DEFAULT);
    view->scrollTo(0);
    for (int i = 0; i < 100 && !onScreen(0); ++i) {
        pump(20);
    }
    const size_t count = control->getDocument()->getPage(0)->getSelectedLayer()->getElementsView().size();
    press(0, {300, 200});
    move(0, {340, 240});
    release(0, {380, 260});
    EXPECT_EQ(control->getDocument()->getPage(0)->getSelectedLayer()->getElementsView().size(), count + 1);
}

std::vector<Case> cases() {
    std::vector<Case> out;
    for (auto gesture: {Gesture::Pen, Gesture::Eraser, Gesture::DeleteEraser, Gesture::RectSelect, Gesture::Text,
                        Gesture::Shape, Gesture::EndpointHandle, Gesture::LaserPointer, Gesture::PdfText,
                        Gesture::SmartSelect, Gesture::VerticalSpace, Gesture::Spline, Gesture::Hand}) {
        out.push_back({Device::Mouse, gesture, Removal::UndoInsert});
    }
    for (auto device: {Device::Stylus, Device::Touch}) {
        for (auto gesture: {Gesture::Pen, Gesture::Eraser, Gesture::RectSelect}) {
            out.push_back({device, gesture, Removal::UndoInsert});
        }
    }
    for (auto removal: {Removal::DeletePage, Removal::DocumentChanged}) {
        for (auto gesture: {Gesture::Pen, Gesture::Eraser, Gesture::RectSelect, Gesture::EndpointHandle}) {
            out.push_back({Device::Mouse, gesture, removal});
        }
        out.push_back({Device::Stylus, Gesture::Pen, removal});
        out.push_back({Device::Touch, Gesture::Pen, removal});
    }
    return out;
}

INSTANTIATE_TEST_SUITE_P(Gestures, PageViewRemoval, ::testing::ValuesIn(cases()), caseName);

class PageMovedMidGesture: public PageViewRemoval {};

TEST_P(PageMovedMidGesture, strokeStaysOnItsPage) {
    ASSERT_NO_FATAL_FAILURE(addSecondPage());
    const size_t count = page->getSelectedLayer()->getElementsView().size();
    ASSERT_NO_FATAL_FAILURE(startGesture());
    control->firePageSelected(1);
    control->getPageController().movePagesTowardsBeginning(control->getPageController().selectedPages());
    ASSERT_EQ(control->getDocument()->indexOf(page), 0U);
    pump(20);
    view->scrollTo(0);
    for (int i = 0; i < 100 && !onScreen(0); ++i) {
        pump(20);
    }
    move(0, {240, 200});
    release(0, {240, 200});
    EXPECT_EQ(page->getSelectedLayer()->getElementsView().size(), count + 1);
}

INSTANTIATE_TEST_SUITE_P(Gestures, PageMovedMidGesture,
                         ::testing::Values(Case{Device::Mouse, Gesture::Pen, Removal::UndoInsert},
                                           Case{Device::Stylus, Gesture::Pen, Removal::UndoInsert}),
                         caseName);

/// The set square sits on a page view too
class GeometryToolPageRemoval: public PageViewRemoval {};

TEST_P(GeometryToolPageRemoval, toolGoesWithItsPage) {
    ASSERT_NO_FATAL_FAILURE(addSecondPage());
    control->getToolController().selectTool(TOOL_PEN);
    control->firePageSelected(1);
    control->getActionDatabase()->fireChangeActionState(Action::SETSQUARE, true);
    ASSERT_NE(input->getGeometryToolInputHandler(), nullptr);
    UndoRedoController::undo(control.get());
    EXPECT_EQ(input->getGeometryToolInputHandler(), nullptr);
}

INSTANTIATE_TEST_SUITE_P(Setsquare, GeometryToolPageRemoval,
                         ::testing::Values(Case{Device::Mouse, Gesture::Pen, Removal::UndoInsert}), caseName);

}  // namespace
