/*
 * Xournal++
 *
 * The main window destroyed while something on the canvas is in use: nothing may reach a destroyed page view, and
 * what was selected is where it was.
 *
 * @license GNU GPLv2 or later
 */

#include <gtest/gtest.h>

#include "../TextEditorTestPeer.h"
#include "../control/ToolFixture.h"
#include "control/ToolEnums.h"
#include "control/ToolHandler.h"
#include "control/tools/TextEditor.h"
#include "control/toolstyle/ToolController.h"  // for ToolController

namespace {

enum class Drag { None, Move, Resize, Rotate };
/// Who goes first: the MainWindow object (and with it the XournalView), or the GTK window (and with it the canvas)
enum class Order { ViewFirst, WidgetFirst };

struct Case {
    Drag drag;
    Order order;
};

std::string caseName(const ::testing::TestParamInfo<Case>& info) {
    static constexpr const char* DRAGS[] = {"Selected", "Moving", "Resizing", "Rotating"};
    return std::string(DRAGS[static_cast<int>(info.param.drag)]) +
           (info.param.order == Order::ViewFirst ? "ViewFirst" : "WidgetFirst");
}

class SelectionTeardown: public ::testing::TestWithParam<Case>, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
    }
    void TearDown() override {
        window.reset();
        pump();
        control.reset();
        if (app) {
            g_object_unref(app);
        }
        pump();
    }
};

TEST_P(SelectionTeardown, theElementsAreWhereTheyWere) {
    addStroke(100);
    addStroke(200);
    control->selectAllOnPage();
    pump();
    EditSelection* sel = xournal->getSelection();
    ASSERT_NE(sel, nullptr);
    ASSERT_EQ(elementCount(), 2U);
    const auto box = sel->getRect();

    if (GetParam().drag != Drag::None) {
        const CursorSelectionType type = GetParam().drag == Drag::Move   ? CURSOR_SELECTION_MOVE :
                                         GetParam().drag == Drag::Resize ? CURSOR_SELECTION_BOTTOM_RIGHT :
                                                                           CURSOR_SELECTION_ROTATE;
        const double zoom = control->getZoomControl()->getZoom();
        const double x = (box.x + box.width) * zoom;
        const double y = (box.y + box.height) * zoom;
        sel->mouseDown(type, x, y);
        sel->mouseMove(x + 40, y + 30, false, false);
    }

    PageRef held = page;
    Control* ctrl = control.get();
    if (GetParam().order == Order::WidgetFirst) {
        gtk_window_destroy(GTK_WINDOW(window->getWindow()));
        pump();
    }
    window.reset();
    pump();

    // A drag which was still running is taken back: both strokes are where they were
    std::vector<double> ys;
    for (const Element* e: held->getSelectedLayer()->getElementsView()) {
        ys.push_back(static_cast<const Stroke*>(e)->getPointVector().front().y);
    }
    EXPECT_EQ(ys, (std::vector<double>{100, 200}));
    // Nothing is left to copy from
    ctrl->getActionDatabase()->fireActivateAction(Action::COPY);
    pump();
}

INSTANTIATE_TEST_SUITE_P(All, SelectionTeardown,
                         ::testing::Values(Case{Drag::None, Order::ViewFirst}, Case{Drag::Move, Order::ViewFirst},
                                           Case{Drag::Resize, Order::ViewFirst}, Case{Drag::Rotate, Order::ViewFirst},
                                           Case{Drag::None, Order::WidgetFirst}, Case{Drag::Move, Order::WidgetFirst},
                                           Case{Drag::Resize, Order::WidgetFirst},
                                           Case{Drag::Rotate, Order::WidgetFirst}),
                         caseName);

/// What else holds a page view while the user works
enum class Busy { Pen, Eraser, RectSelect, Spline, VerticalSpace, PdfText, Text, SetSquare, Compass, Search };

class BusyTeardown: public ::testing::TestWithParam<Busy>, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
    }
    void TearDown() override {
        window.reset();
        pump();
        control.reset();
        if (app) {
            g_object_unref(app);
        }
        pump();
    }

    /// Presses and moves, and leaves the button down
    void drag(double x1, double y1, double x2, double y2) {
        view->onButtonPressEvent(pos(x1, y1, GDK_BUTTON1_MASK));
        view->onMotionNotifyEvent(pos((x1 + x2) / 2, (y1 + y2) / 2, GDK_BUTTON1_MASK));
        view->onMotionNotifyEvent(pos(x2, y2, GDK_BUTTON1_MASK));
    }
};

TEST_P(BusyTeardown, nothingReachesADestroyedView) {
    addStroke(100);
    size_t expected = 1;
    switch (GetParam()) {
        case Busy::Pen:
            choose(TOOL_PEN);
            drag(100, 300, 200, 350);
            break;
        case Busy::Eraser:
            choose(TOOL_ERASER);
            control->getToolHandler()->setEraserType(ERASER_TYPE_DELETE_STROKE);
            drag(300, 100, 400, 100);  // beside the stroke
            break;
        case Busy::RectSelect:
            choose(TOOL_SELECT_RECT);
            drag(50, 50, 300, 300);
            break;
        case Busy::Spline:
            choose(TOOL_PEN);
            control->getToolController().setToolDrawingType(DRAWING_TYPE_SPLINE);
            drag(100, 300, 200, 350);
            break;
        case Busy::VerticalSpace:
            choose(TOOL_VERTICAL_SPACE);
            drag(100, 50, 100, 150);
            break;
        case Busy::PdfText:
            choose(TOOL_SELECT_PDF_TEXT_LINEAR);
            drag(60, 595, 250, 595);
            break;
        case Busy::Text:
            choose(TOOL_TEXT);
            view->onButtonPressEvent(pos(100, 300));
            view->onButtonReleaseEvent(pos(100, 300));
            pump();
            ASSERT_NE(control->getTextEditor(), nullptr);
            TextEditorTestPeer::commitString(control->getTextEditor(), "typed");
            expected = 2;
            break;
        case Busy::SetSquare:
            control->getActionDatabase()->fireChangeActionState(Action::SETSQUARE, true);
            break;
        case Busy::Compass:
            control->getActionDatabase()->fireChangeActionState(Action::COMPASS, true);
            break;
        case Busy::Search: {
            size_t found = 0;
            XojPdfRectangle match;
            ASSERT_TRUE(view->searchTextOnPage("link", 1, &found, &match));
            break;
        }
    }
    pump();
    PageRef held = page;
    window.reset();
    pump();
    // Typed text is kept, half a gesture is not
    EXPECT_EQ(held->getSelectedLayer()->getElementsView().size(), expected);
}

std::string busyName(const ::testing::TestParamInfo<Busy>& info) {
    static constexpr const char* NAMES[] = {"Pen",     "Eraser", "RectSelect", "Spline",  "VerticalSpace",
                                            "PdfText", "Text",   "SetSquare",  "Compass", "Search"};
    return NAMES[static_cast<int>(info.param)];
}

INSTANTIATE_TEST_SUITE_P(All, BusyTeardown,
                         ::testing::Values(Busy::Pen, Busy::Eraser, Busy::RectSelect, Busy::Spline, Busy::VerticalSpace,
                                           Busy::PdfText, Busy::Text, Busy::SetSquare, Busy::Compass, Busy::Search),
                         busyName);

}  // namespace
