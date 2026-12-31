/*
 * Xournal++
 *
 * What every tool does on the canvas, as one table: the gesture a press starts, the pointer, what choosing the tool
 * does to a selection and to a text being edited, PDF links, the toolbar item. Then the two tools whose gestures
 * move first to the tool objects (vertical space, laser pointer), followed through a whole gesture.
 *
 * The table must not change while the answers move from checks on ToolType to the tool objects; only
 * PageViewTestPeer, which reads the state of the page view, follows the code.
 *
 * @license GNU GPLv2 or later
 */

#include <array>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <adwaita.h>
#include <gdk/gdkkeysyms.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../PageViewTestPeer.h"
#include "../TextEditorTestPeer.h"
#include "control/Control.h"
#include "control/ToolHandler.h"
#include "control/actions/ActionDatabase.h"
#include "control/settings/Settings.h"
#include "control/tools/EditSelection.h"
#include "control/tools/TextEditor.h"
#include "control/toolstyle/ToolController.h"
#include "control/zoom/ZoomControl.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/PdfFloatingToolbox.h"
#include "gui/XournalView.h"
#include "gui/XournalppCursor.h"
#include "gui/inputdevices/InputContext.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/inputdevices/PositionInputData.h"
#include "gui/toolbarMenubar/AbstractToolItem.h"
#include "gui/toolbarMenubar/ToolMenuHandler.h"
#include "gui/widgets/XournalWidget.h"
#include "model/Document.h"
#include "model/DocumentWrite.h"
#include "model/Layer.h"
#include "model/Stroke.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "undo/UndoRedoHandler.h"
#include "util/raii/GObjectSPtr.h"

#include "ToolFixture.h"

namespace {

/**
 * One row per tool type:
 *  - press: what a press on the page starts (see PageViewTestPeer::gesture)
 *  - cursor, pressed: the pointer over the page, idle and with the button down ("texture" for a drawn cursor)
 *  - keeps: whether choosing the tool keeps an existing selection
 *  - text: what choosing the tool does to a text being edited: "open", "closed", or "selected" (closed and the text
 *    element selected)
 *  - link: how a PDF link is followed with the tool: "click", "ctrl" (only Ctrl+click) or "never"
 *  - freehand: whether an ongoing gesture counts as a freehand stroke (the canvas then keeps the widget still)
 *  - item: the toolbar item which chooses the tool alone, or nullptr
 */
struct Row {
    ToolType type;
    const char* press;
    const char* cursor;
    const char* pressed;
    bool keeps;
    const char* text;
    const char* link;
    bool freehand;
    const char* item;
};

constexpr std::array<Row, TOOL_COUNT> ROWS{{
        {TOOL_PEN, "stroke", "texture", "texture", false, "closed", "ctrl", true, "PEN"},
        {TOOL_ERASER, "eraser", "texture", "texture", false, "closed", "ctrl", true, "ERASER"},
        {TOOL_HIGHLIGHTER, "stroke", "texture", "texture", false, "closed", "ctrl", true, "HIGHLIGHTER"},
        {TOOL_TEXT, "text", "text", "text", false, "open", "ctrl", false, "TEXT"},
        {TOOL_IMAGE, "image", "crosshair", "crosshair", false, "closed", "ctrl", false, "IMAGE"},
        {TOOL_SELECT_RECT, "rect", "crosshair", "crosshair", true, "selected", "ctrl", false, "SELECT_RECTANGLE"},
        {TOOL_SELECT_REGION, "lasso", "crosshair", "crosshair", true, "selected", "ctrl", false, "SELECT_REGION"},
        {TOOL_SELECT_MULTILAYER_RECT, "rect+layers", "crosshair", "crosshair", true, "selected", "ctrl", false,
         "SELECT_MULTILAYER_RECTANGLE"},
        {TOOL_SELECT_MULTILAYER_REGION, "lasso+layers", "crosshair", "crosshair", true, "selected", "ctrl", false,
         "SELECT_MULTILAYER_REGION"},
        {TOOL_SELECT_OBJECT, "", "default", "default", true, "selected", "ctrl", false, "SELECT_OBJECT"},
        {TOOL_PLAY_OBJECT, "", "pointer", "pointer", true, "closed", "ctrl", false, "PLAY_OBJECT"},
        {TOOL_VERTICAL_SPACE, "vspace", "ns-resize", "ns-resize", false, "closed", "ctrl", false, "VERTICAL_SPACE"},
        {TOOL_HAND, "", "grab", "grabbing", true, "closed", "click", false, "HAND"},
        {TOOL_DRAW_RECT, "", "crosshair", "crosshair", true, "closed", "ctrl", false, nullptr},
        {TOOL_DRAW_ELLIPSE, "", "crosshair", "crosshair", true, "closed", "ctrl", false, nullptr},
        {TOOL_DRAW_ARROW, "", "crosshair", "crosshair", true, "closed", "ctrl", false, nullptr},
        {TOOL_DRAW_DOUBLE_ARROW, "", "crosshair", "crosshair", true, "closed", "ctrl", false, nullptr},
        {TOOL_DRAW_COORDINATE_SYSTEM, "", "crosshair", "crosshair", true, "closed", "ctrl", false, nullptr},
        {TOOL_DRAW_SPLINE, "", "crosshair", "crosshair", true, "closed", "ctrl", false, nullptr},
        {TOOL_SELECT_PDF_TEXT_LINEAR, "pdftext", "text", "text", true, "closed", "click", false,
         "SELECT_PDF_TEXT_LINEAR"},
        {TOOL_SELECT_PDF_TEXT_RECT, "pdftext", "crosshair", "crosshair", false, "closed", "click", false,
         "SELECT_PDF_TEXT_RECT"},
        {TOOL_LASER_POINTER_PEN, "laser", "texture", "texture", true, "closed", "ctrl", true, nullptr},
        {TOOL_LASER_POINTER_HIGHLIGHTER, "laser", "texture", "texture", true, "closed", "ctrl", true, nullptr},
        {TOOL_LINK, "", "pointer", "pointer", true, "closed", "never", false, "LINK"},
        {TOOL_LATEX, "latex", "text", "text", false, "closed", "ctrl", false, "MATH_TEX"},
        {TOOL_SMART_SELECT, "smart", "default", "default", true, "selected", "click", false, "SMART_SELECT"},
        {TOOL_SHAPE, "shape", "crosshair", "crosshair", false, "closed", "ctrl", false, nullptr},
}};

/// Names a failing row instead of dumping its bytes
void PrintTo(const Row& row, std::ostream* out) { *out << toolTypeToString(row.type); }

class ToolCharacterizationGtk: public ::testing::TestWithParam<Row>, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
    }
    void TearDown() override { tearDown(); }
};

TEST_P(ToolCharacterizationGtk, pressAndCursor) {
    const Row& row = GetParam();
    choose(row.type);
    control->getCursor()->setInsidePage(true);
    control->getCursor()->updateCursor();
    EXPECT_EQ(cursorName(), row.cursor);
    view->onButtonPressEvent(pos(200, 200));
    EXPECT_EQ(PageViewTestPeer::gesture(view, control.get()), row.press);
    EXPECT_EQ(cursorName(), row.pressed);
}

TEST_P(ToolCharacterizationGtk, whatChoosingItDoesToASelection) {
    const Row& row = GetParam();
    Stroke* stroke = addStroke(300);
    choose(TOOL_SELECT_RECT);
    auto sel = SelectionFactory::createFromElementOnActiveLayer(control.get(), page, view, stroke);
    xournal->setSelection(sel.release());
    ASSERT_NE(xournal->getSelection(), nullptr);
    choose(row.type);
    EXPECT_EQ(xournal->getSelection() != nullptr, row.keeps);
    EXPECT_EQ(control->getToolHandler()->getToolType(), row.type);
}

TEST_P(ToolCharacterizationGtk, whatChoosingItDoesToATextBeingEdited) {
    const Row& row = GetParam();
    auto text = std::make_unique<Text>();
    text->setText("some words");
    text->move(100, 300);
    edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(text)); });
    choose(TOOL_TEXT);
    view->startText(105, 305);
    ASSERT_NE(xournal->getTextEditor(), nullptr);
    choose(row.type);
    const std::string after = xournal->getTextEditor() ? "open" : xournal->getSelection() ? "selected" : "closed";
    EXPECT_EQ(after, row.text);
}

TEST_P(ToolCharacterizationGtk, handOverAPdfLink) {
    const Row& row = GetParam();
    choose(row.type);
    auto* cursor = control->getCursor();
    cursor->setInsidePage(true);
    cursor->setIsLinkHighlighted(true);
    cursor->updateCursor();
    // The link tool shows its own pointer over a link element
    EXPECT_EQ(cursorName(), row.type == TOOL_LINK ? "alias" : "pointer");
}

TEST_P(ToolCharacterizationGtk, onlyThePlayToolFadesElementsWithoutRecording) {
    const Row& row = GetParam();
    addStroke(300);
    choose(row.type);
    view->rerenderPage();
    auto darkest = [&]() {
        int best = 255;
        cairo_surface_t* buffer = PageViewTestPeer::buffer(view);
        if (buffer) {
            cairo_surface_flush(buffer);
            const auto* data = cairo_image_surface_get_data(buffer);
            const int stride = cairo_image_surface_get_stride(buffer);
            const double scale = view->getDpiScaleFactor();
            const int x = static_cast<int>(130 * scale);
            for (int y = static_cast<int>(296 * scale); y < static_cast<int>(304 * scale); ++y) {
                best = std::min<int>(best, data[y * stride + 4 * x]);
            }
        }
        return best;
    };
    auto settled = [&]() {
        const gint64 end = g_get_monotonic_time() + 300 * 1000;
        while (g_get_monotonic_time() < end) {
            g_main_context_iteration(nullptr, false);
        }
    };
    settled();
    if (row.type == TOOL_PLAY_OBJECT) {
        EXPECT_GT(darkest(), 100);
        EXPECT_LT(darkest(), 250);
    } else {
        EXPECT_LT(darkest(), 30);
    }
}

TEST_P(ToolCharacterizationGtk, pdfLinks) {
    const Row& row = GetParam();
    auto followed = [&](GdkModifierType state) {
        view->onButtonPressEvent(pos(100, 594, state));
        const bool press = PageViewTestPeer::linkPressed(view);
        view->cancelActiveToolInput();
        xournal->endTextAllPages();
        control->getWindow()->getPdfToolbox()->userCancelSelection();
        return press;
    };
    choose(row.type);
    const bool plain = followed(GdkModifierType(0));
    const bool ctrl = followed(GDK_CONTROL_MASK);
    EXPECT_EQ(std::string(plain ? "click" : ctrl ? "ctrl" : "never"), row.link);
}

TEST_P(ToolCharacterizationGtk, freehandStroke) {
    const Row& row = GetParam();
    choose(row.type);
    auto* input = GTK_XOURNAL(xournal->getWidget())->input;
    const auto origin = view->getPixelPosition();
    InputEvent e;
    e.type = BUTTON_PRESS_EVENT;
    e.device = gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(xournal->getWidget())));
    e.deviceId = device;
    e.timestamp = 100;
    e.relative = {origin.x + 200.0, origin.y + 200.0};
    e.absolute = e.relative;
    e.button = 1;
    e.deviceName = "test device";
    e.deviceClass = INPUT_DEVICE_MOUSE;
    input->dispatchMouseEventForTest(e);
    EXPECT_EQ(input->isMotionBacklogEnabledForEvent(e), row.freehand);
}

TEST_P(ToolCharacterizationGtk, toolbarItem) {
    const Row& row = GetParam();
    if (!row.item) {
        GTEST_SKIP() << "No toolbar item of its own";
    }
    AbstractToolItem* item = nullptr;
    for (const auto& i: window->getToolMenuHandler()->getToolItems()) {
        if (i->getId() == row.item) {
            item = i.get();
        }
    }
    ASSERT_NE(item, nullptr);
    auto widget = item->createItem(true);
    ASSERT_TRUE(GTK_IS_ACTIONABLE(widget.get()));
    EXPECT_STREQ(gtk_actionable_get_action_name(GTK_ACTIONABLE(widget.get())), "win.select-tool");
    GVariant* target = gtk_actionable_get_action_target_value(GTK_ACTIONABLE(widget.get()));
    ASSERT_NE(target, nullptr);
    EXPECT_EQ(g_variant_get_uint64(target), static_cast<guint64>(row.type));
}

INSTANTIATE_TEST_SUITE_P(Tools, ToolCharacterizationGtk, ::testing::ValuesIn(ROWS),
                         [](const auto& info) { return std::string(toolTypeToString(info.param.type)); });

/// The drawing modes and eraser modes pick other gestures
class ToolGestureModes: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
    }
    void TearDown() override { tearDown(); }

    std::string pressed() {
        view->onButtonPressEvent(pos(200, 200));
        std::string result = PageViewTestPeer::gesture(view, control.get());
        view->cancelActiveToolInput();
        return result;
    }
};

TEST_F(ToolGestureModes, drawingModes) {
    ToolHandler* tools = control->getToolHandler();
    for (ToolType type: {TOOL_PEN, TOOL_HIGHLIGHTER}) {
        choose(type);
        tools->setDrawingType(DRAWING_TYPE_DEFAULT);
        EXPECT_EQ(pressed(), "stroke");
        tools->setDrawingType(DRAWING_TYPE_SHAPE_RECOGNIZER);
        EXPECT_EQ(pressed(), "stroke");
        tools->setDrawingType(DRAWING_TYPE_COORDINATE_SYSTEM);
        EXPECT_EQ(pressed(), "coordinates");
        tools->setDrawingType(DRAWING_TYPE_SPLINE);
        EXPECT_EQ(pressed(), "spline");
        tools->setDrawingType(DRAWING_TYPE_DEFAULT);
    }
}

TEST_F(ToolGestureModes, eraserModes) {
    ToolHandler* tools = control->getToolHandler();
    choose(TOOL_ERASER);
    tools->setEraserType(ERASER_TYPE_DEFAULT);
    EXPECT_EQ(pressed(), "eraser");
    tools->setEraserType(ERASER_TYPE_DELETE_STROKE);
    EXPECT_EQ(pressed(), "eraser");
    tools->setEraserType(ERASER_TYPE_WHITEOUT);
    EXPECT_EQ(pressed(), "stroke");
}

/**
 * The actions enabled for a tool: s size, f fill, c colour, a alignment, j justify, b bold (and the other text
 * formats), x coordinate system, p spline, r recognizer
 */
std::string enabledActions(const ActionDatabase& db) {
    static constexpr std::pair<Action, char> ACTIONS[] = {{Action::TOOL_SIZE, 's'},
                                                          {Action::TOOL_FILL, 'f'},
                                                          {Action::TOOL_COLOR, 'c'},
                                                          {Action::TEXT_ALIGNMENT, 'a'},
                                                          {Action::TEXT_JUSTIFY, 'j'},
                                                          {Action::TEXT_BOLD, 'b'},
                                                          {Action::TOOL_DRAW_COORDINATE_SYSTEM, 'x'},
                                                          {Action::TOOL_DRAW_SPLINE, 'p'},
                                                          {Action::TOOL_DRAW_SHAPE_RECOGNIZER, 'r'}};
    std::string out;
    for (const auto& [action, letter]: ACTIONS) {
        if (db.isActionEnabled(action)) {
            out += letter;
        }
    }
    return out;
}

using ToolActions = ToolGestureModes;

TEST_F(ToolActions, ofEveryTool) {
    const std::map<ToolType, const char*> expected{{TOOL_PEN, "sfcxpr"},
                                                   {TOOL_ERASER, "s"},
                                                   {TOOL_HIGHLIGHTER, "sfcxpr"},
                                                   {TOOL_TEXT, "cajb"},
                                                   {TOOL_SELECT_PDF_TEXT_LINEAR, "c"},
                                                   {TOOL_SELECT_PDF_TEXT_RECT, "c"},
                                                   {TOOL_LASER_POINTER_PEN, "sc"},
                                                   {TOOL_LASER_POINTER_HIGHLIGHTER, "sc"},
                                                   {TOOL_LATEX, "c"},
                                                   {TOOL_SMART_SELECT, "c"},
                                                   {TOOL_SHAPE, "sfc"}};
    for (const Row& row: ROWS) {
        SCOPED_TRACE(toolTypeToString(row.type));
        choose(row.type);
        const auto it = expected.find(row.type);
        EXPECT_EQ(enabledActions(*control->getActionDatabase()), it == expected.end() ? "" : it->second);
    }
}

/// The Text tool formats the next new text box; the palette colours the text being written with it and Smart Select
using ToolTextEditing = ToolGestureModes;

TEST_F(ToolTextEditing, formattingAndColourByTool) {
    for (ToolType type: {TOOL_TEXT, TOOL_SMART_SELECT, TOOL_PEN}) {
        SCOPED_TRACE(toolTypeToString(type));
        choose(type);
        view->startText(300, 300);
        ASSERT_NE(view->getTextEditor(), nullptr);
        TextEditorTestPeer::commitString(view->getTextEditor(), "words");
        const Color other(0x123400U + static_cast<uint32_t>(type));  // one no earlier text has
        control->getActionDatabase()->fireChangeActionState(Action::TOOL_COLOR, other);
        const Color written = view->getTextEditor()->getTextElement()->getColor();
        EXPECT_EQ((uint32_t(written) & 0xffffffU) == (uint32_t(other) & 0xffffffU), type != TOOL_PEN);
        view->endText();
        pump();
        const bool formats = type == TOOL_TEXT;
        EXPECT_EQ(control->getActionDatabase()->isActionEnabled(Action::TEXT_BOLD), formats);
        EXPECT_EQ(control->getActionDatabase()->isActionEnabled(Action::TEXT_SUBSCRIPT), formats);
    }
}

using VerticalSpaceGesture = ToolGestureModes;

TEST_F(VerticalSpaceGesture, movesWhatLiesBelowAsOneUndoStep) {
    Stroke* above = addStroke(100);
    Stroke* below = addStroke(300);
    choose(TOOL_VERTICAL_SPACE);
    auto* undo = control->getUndoRedoHandler();
    const bool couldUndo = undo->canUndo();
    view->onButtonPressEvent(pos(100, 200));
    view->onMotionNotifyEvent(pos(100, 260));
    view->onButtonReleaseEvent(pos(100, 260));
    EXPECT_DOUBLE_EQ(below->getPoint(0).y, 360);
    EXPECT_DOUBLE_EQ(above->getPoint(0).y, 100);
    EXPECT_EQ(PageViewTestPeer::gesture(view, control.get()), "");
    EXPECT_TRUE(undo->canUndo());
    undo->undo();
    EXPECT_DOUBLE_EQ(below->getPoint(0).y, 300);
    EXPECT_EQ(undo->canUndo(), couldUndo);
}

TEST_F(VerticalSpaceGesture, controlMovesWhatLiesAbove) {
    Stroke* above = addStroke(100);
    Stroke* below = addStroke(300);
    choose(TOOL_VERTICAL_SPACE);
    view->onButtonPressEvent(pos(100, 200));
    KeyEvent key{};
    key.keyval = GDK_KEY_Control_L;
    EXPECT_TRUE(view->onKeyPressEvent(key));
    view->onMotionNotifyEvent(pos(100, 180));
    view->onButtonReleaseEvent(pos(100, 180));
    EXPECT_DOUBLE_EQ(above->getPoint(0).y, 80);
    EXPECT_DOUBLE_EQ(below->getPoint(0).y, 300);
}

/// The keyboard still reaches the gesture when the page has been scrolled away, or is not laid out yet
TEST_F(VerticalSpaceGesture, controlTurnsItOnAPageOutOfSight) {
    Stroke* above = addStroke(100);
    choose(TOOL_VERTICAL_SPACE);
    view->onButtonPressEvent(pos(100, 200));
    view->setIsVisible(false);
    ASSERT_TRUE(view->getVisiblePart().empty());
    KeyEvent key{};
    key.keyval = GDK_KEY_Control_L;
    EXPECT_TRUE(view->onKeyPressEvent(key));
    view->onMotionNotifyEvent(pos(100, 180));
    view->onButtonReleaseEvent(pos(100, 180));
    EXPECT_DOUBLE_EQ(above->getPoint(0).y, 80);
}

TEST_F(VerticalSpaceGesture, aCancelledSequenceKeepsTheMove) {
    Stroke* below = addStroke(300);
    choose(TOOL_VERTICAL_SPACE);
    view->onButtonPressEvent(pos(100, 200));
    view->onMotionNotifyEvent(pos(100, 260));
    view->onSequenceCancelEvent(device);
    EXPECT_DOUBLE_EQ(below->getPoint(0).y, 360);
    EXPECT_EQ(PageViewTestPeer::gesture(view, control.get()), "");
    control->getUndoRedoHandler()->undo();
    EXPECT_DOUBLE_EQ(below->getPoint(0).y, 300);
}

TEST_F(VerticalSpaceGesture, choosingAToolEndsItAndAnAbandonedOneIsReverted) {
    Stroke* below = addStroke(300);
    choose(TOOL_VERTICAL_SPACE);
    view->onButtonPressEvent(pos(100, 200));
    view->onMotionNotifyEvent(pos(100, 260));
    choose(TOOL_PEN);
    EXPECT_DOUBLE_EQ(below->getPoint(0).y, 360);
    EXPECT_EQ(PageViewTestPeer::gesture(view, control.get()), "");

    choose(TOOL_VERTICAL_SPACE);
    view->onButtonPressEvent(pos(100, 200));
    view->onMotionNotifyEvent(pos(100, 300));
    view->abandonGesture();
    EXPECT_DOUBLE_EQ(below->getPoint(0).y, 360);
    EXPECT_EQ(elementCount(), 1U);
    EXPECT_EQ(PageViewTestPeer::gesture(view, control.get()), "");
}

using LaserPointerGesture = ToolGestureModes;

TEST_F(LaserPointerGesture, drawsNothingIntoThePage) {
    choose(TOOL_LASER_POINTER_PEN);
    auto* undo = control->getUndoRedoHandler();
    const bool couldUndo = undo->canUndo();
    view->onButtonPressEvent(pos(100, 200));
    view->onMotionNotifyEvent(pos(200, 260));
    view->onButtonReleaseEvent(pos(200, 260));
    EXPECT_EQ(elementCount(), 0U);
    EXPECT_EQ(undo->canUndo(), couldUndo);
    // The stroke stays visible until it fades, and the next one joins it
    EXPECT_EQ(PageViewTestPeer::gesture(view, control.get()), "laser");
    view->onButtonPressEvent(pos(120, 200));
    view->onSequenceCancelEvent(device);
    EXPECT_EQ(PageViewTestPeer::gesture(view, control.get()), "laser") << "the finished stroke still fades";
}

TEST_F(LaserPointerGesture, aCancelledFirstStrokeLeavesNothing) {
    choose(TOOL_LASER_POINTER_HIGHLIGHTER);
    view->onButtonPressEvent(pos(100, 200));
    view->onMotionNotifyEvent(pos(200, 260));
    view->onSequenceCancelEvent(device);
    EXPECT_EQ(PageViewTestPeer::gesture(view, control.get()), "");
    EXPECT_EQ(elementCount(), 0U);
}

}  // namespace
