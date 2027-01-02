/*
 * Xournal++
 *
 * A whole gesture of the drawing tools and the small tools: release, cancel, tool change, second press, keys, undo and
 * the page view going away, in every drawing and eraser mode. The table must not change while the gestures move from
 * the page view to the tool objects; only PageViewTestPeer follows the code.
 *
 * @license GNU GPLv2 or later
 */

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <adwaita.h>
#include <gdk/gdkkeysyms.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../PageViewTestPeer.h"
#include "control/ToolHandler.h"
#include "control/settings/LatexSettings.h"
#include "gui/inputdevices/InputEvents.h"
#include "model/Element.h"
#include "undo/UndoRedoHandler.h"

#include "ToolFixture.h"

namespace {

enum class Scenario { RELEASE, CANCEL, TOOL_CHANGE, SECOND_PRESS, ESCAPE, UNDO, ABANDON };
constexpr std::array<const char*, 7> SCENARIO_NAMES{"release", "cancel", "toolChange", "secondPress",
                                                    "escape",  "undo",   "abandon"};

struct Case {
    const char* name;
    ToolType type;
    DrawingType drawing;
    EraserType eraser;
    ShapeToolKind shape;
    /// The outcome of each scenario: "during the motion | elements, gesture left, new windows, undo steps"
    std::array<const char*, 7> expected;
};

class ToolGestureCharacterizationGtk: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
    }

    void start(const Case& c) {
        setUp();
        // The LaTeX tool ends in an error box, whether TeX is installed or not
        control->getSettings()->latexSettings.genCmd = "xoj-no-such-tex";
        control->getSettings()->setStrokeRecognizerMinSize(10);
        // The image tool opens a file dialog, in a folder where no file changes: when one does, GTK (seen with 4.24)
        // asks for its details, and uses the list of the dialog after the answer even if the dialog has been closed
        // meanwhile (gtk_file_system_model_one_query_done). With freed memory filled, that ended 1 of 30 runs of this
        // test
        fs::create_directories(imageFolder);
        control->getSettings()->setLastImagePath(imageFolder);
        choose(c.type);
        ToolHandler* tools = control->getToolHandler();
        if (c.type == TOOL_PEN || c.type == TOOL_HIGHLIGHTER) {
            tools->setDrawingType(c.drawing);
        }
        if (c.type == TOOL_ERASER) {
            tools->setEraserType(c.eraser);
        }
        if (c.type == TOOL_SHAPE) {
            tools->setShapeKind(c.shape);
        }
        // Something to erase and to play under the pointer
        Stroke* under = addStroke(200);
        under->setAudioFilename("no-such-recording.ogg");
    }

    std::string elements() const {
        std::string out;
        for (const Element* e: page->getSelectedLayer()->getElementsView()) {
            switch (e->getType()) {
                case ELEMENT_STROKE: {
                    const auto kind = static_cast<const Stroke*>(e)->getToolType();
                    out += kind == StrokeTool::PEN ? "p" : kind == StrokeTool::HIGHLIGHTER ? "h" : "w";
                    break;
                }
                case ELEMENT_SHAPE:
                    out += "S";
                    break;
                default:
                    out += "?";
            }
        }
        return out;
    }

    static int windows() { return static_cast<int>(g_list_model_get_n_items(gtk_window_get_toplevels())); }

    void key(guint keyval) {
        KeyEvent event{};
        event.keyval = keyval;
        view->onKeyPressEvent(event);
        view->onKeyReleaseEvent(event);
    }

    std::string run(const Case& c, Scenario scenario) {
        start(c);
        const int before = windows();
        view->onButtonPressEvent(pos(100, 200));
        view->onMotionNotifyEvent(pos(150, 200));
        view->onMotionNotifyEvent(pos(200, 200));
        const std::string during = PageViewTestPeer::gesture(view, control.get());
        auto release = [&] { view->onButtonReleaseEvent(pos(200, 200)); };
        switch (scenario) {
            case Scenario::RELEASE:
                release();
                break;
            case Scenario::CANCEL:
                view->onSequenceCancelEvent(device);
                break;
            case Scenario::TOOL_CHANGE:
                choose(TOOL_HAND);
                view->onMotionNotifyEvent(pos(250, 200));
                release();
                break;
            case Scenario::SECOND_PRESS:
                view->onButtonPressEvent(pos(120, 240));
                view->onMotionNotifyEvent(pos(220, 240));
                release();
                break;
            case Scenario::ESCAPE:
                key(GDK_KEY_Escape);
                view->onMotionNotifyEvent(pos(250, 200));
                release();
                break;
            case Scenario::UNDO:
                release();
                if (control->getUndoRedoHandler()->canUndo()) {
                    control->getUndoRedoHandler()->undo();
                }
                break;
            case Scenario::ABANDON:
                view->abandonGesture();
                break;
        }
        pump();
        std::string result = during + " | " + elements() + " g=" + PageViewTestPeer::gesture(view, control.get()) +
                             " w=" + std::to_string(windows() - before);
        int steps = 0;
        while (control->getUndoRedoHandler()->canUndo() && steps < 10) {
            control->getUndoRedoHandler()->undo();
            ++steps;
        }
        result += " u=" + std::to_string(steps);
        closeDialogs(before);
        control->getSettings()->setLastImagePath({});
        tearDown();
        return result;
    }

    static void closeDialogs(int keep) {
        GListModel* toplevels = gtk_window_get_toplevels();
        while (static_cast<int>(g_list_model_get_n_items(toplevels)) > keep) {
            auto* last = GTK_WINDOW(g_list_model_get_item(toplevels, g_list_model_get_n_items(toplevels) - 1));
            g_object_unref(last);
            gtk_window_destroy(last);
            pump();
        }
    }

    const fs::path imageFolder = fs::path(g_get_tmp_dir()) / ("xoj-tool-gestures-" + std::to_string(getpid()));

    void TearDown() override {
        std::error_code ignored;
        fs::remove(imageFolder, ignored);
    }
};

constexpr DrawingType PLAIN = DRAWING_TYPE_DEFAULT;
constexpr EraserType NO_ERASER = ERASER_TYPE_DEFAULT;
constexpr ShapeToolKind RECT = ShapeToolKind::Rectangle;

const std::vector<Case> CASES{
        {"pen",
         TOOL_PEN,
         PLAIN,
         NO_ERASER,
         RECT,
         {"stroke | pp g= w=0 u=1", "stroke | p g= w=0 u=0", "stroke | p g= w=0 u=0", "stroke | pp g= w=0 u=1",
          "stroke | p g= w=0 u=0", "stroke | p g= w=0 u=0", "stroke | p g=stroke w=0 u=0"}},
        {"highlighter",
         TOOL_HIGHLIGHTER,
         PLAIN,
         NO_ERASER,
         RECT,
         {"stroke | ph g= w=0 u=1", "stroke | p g= w=0 u=0", "stroke | p g= w=0 u=0", "stroke | ph g= w=0 u=1",
          "stroke | p g= w=0 u=0", "stroke | p g= w=0 u=0", "stroke | p g=stroke w=0 u=0"}},
        {"penRecognizer",
         TOOL_PEN,
         DRAWING_TYPE_SHAPE_RECOGNIZER,
         NO_ERASER,
         RECT,
         {"stroke | pS g= w=0 u=1", "stroke | p g= w=0 u=0", "stroke | p g= w=0 u=0", "stroke | pS g= w=0 u=1",
          "stroke | p g= w=0 u=0", "stroke | p g= w=0 u=0", "stroke | p g=stroke w=0 u=0"}},
        {"highlighterRecognizer",
         TOOL_HIGHLIGHTER,
         DRAWING_TYPE_SHAPE_RECOGNIZER,
         NO_ERASER,
         RECT,
         {"stroke | ph g= w=0 u=1", "stroke | p g= w=0 u=0", "stroke | p g= w=0 u=0", "stroke | ph g= w=0 u=1",
          "stroke | p g= w=0 u=0", "stroke | p g= w=0 u=0", "stroke | p g=stroke w=0 u=0"}},
        {"penCoordinates",
         TOOL_PEN,
         DRAWING_TYPE_COORDINATE_SYSTEM,
         NO_ERASER,
         RECT,
         {"coordinates | pp g= w=0 u=1", "coordinates | p g= w=0 u=0", "coordinates | p g= w=0 u=0",
          "coordinates | pp g= w=0 u=1", "coordinates | p g= w=0 u=0", "coordinates | p g= w=0 u=0",
          "coordinates | p g=coordinates w=0 u=0"}},
        {"penSpline",
         TOOL_PEN,
         DRAWING_TYPE_SPLINE,
         NO_ERASER,
         RECT,
         {"spline | p g=spline w=0 u=0", "spline | p g= w=0 u=0", "spline | p g= w=0 u=0",
          "spline | p g=spline w=0 u=0", "spline | p g= w=0 u=0", "spline | p g=spline w=0 u=0",
          "spline | p g=spline w=0 u=0"}},
        {"eraser",
         TOOL_ERASER,
         PLAIN,
         ERASER_TYPE_DEFAULT,
         RECT,
         {"eraser | ppp g= w=0 u=1", "eraser | ppp g= w=0 u=1", "eraser | ppp g= w=0 u=1", "eraser | ppp g= w=0 u=1",
          "eraser | ppp g= w=0 u=1", "eraser | p g= w=0 u=0", "eraser | p g= w=0 u=0"}},
        {"eraserDeletes",
         TOOL_ERASER,
         PLAIN,
         ERASER_TYPE_DELETE_STROKE,
         RECT,
         {"eraser |  g= w=0 u=1", "eraser |  g= w=0 u=1", "eraser |  g= w=0 u=1", "eraser |  g= w=0 u=1",
          "eraser |  g= w=0 u=1", "eraser | p g= w=0 u=0", "eraser | p g= w=0 u=0"}},
        {"eraserWhiteout",
         TOOL_ERASER,
         PLAIN,
         ERASER_TYPE_WHITEOUT,
         RECT,
         {"stroke | pw g= w=0 u=1", "stroke | p g= w=0 u=0", "stroke | p g= w=0 u=0", "stroke | pw g= w=0 u=1",
          "stroke | p g= w=0 u=0", "stroke | p g= w=0 u=0", "stroke | p g=stroke w=0 u=0"}},
        {"shape",
         TOOL_SHAPE,
         PLAIN,
         NO_ERASER,
         RECT,
         {"shape | pS g= w=0 u=1", "shape | p g= w=0 u=0", "shape | p g= w=0 u=0", "shape | pS g= w=0 u=1",
          "shape | p g= w=0 u=0", "shape | p g= w=0 u=0", "shape | p g=shape w=0 u=0"}},
        {"image",
         TOOL_IMAGE,
         PLAIN,
         NO_ERASER,
         RECT,
         {"image | p g= w=1 u=0", "image | p g= w=0 u=0", "image | p g= w=0 u=0", "image | p g= w=1 u=0",
          "image | p g= w=0 u=0", "image | p g= w=1 u=0", "image | p g=image w=0 u=0"}},
        {"latex",
         TOOL_LATEX,
         PLAIN,
         NO_ERASER,
         RECT,
         {"latex | p g= w=1 u=0", "latex | p g= w=0 u=0", "latex | p g= w=0 u=0", "latex | p g= w=1 u=0",
          "latex | p g= w=0 u=0", "latex | p g= w=1 u=0", "latex | p g=latex w=0 u=0"}},
        {"playObject",
         TOOL_PLAY_OBJECT,
         PLAIN,
         NO_ERASER,
         RECT,
         {" | p g= w=0 u=0", " | p g= w=0 u=0", " | p g= w=0 u=0", " | p g= w=0 u=0", " | p g= w=0 u=0",
          " | p g= w=0 u=0", " | p g= w=0 u=0"}},
        {"hand",
         TOOL_HAND,
         PLAIN,
         NO_ERASER,
         RECT,
         {" | p g= w=0 u=0", " | p g= w=0 u=0", " | p g= w=0 u=0", " | p g= w=0 u=0", " | p g= w=0 u=0",
          " | p g= w=0 u=0", " | p g= w=0 u=0"}},
};

TEST_F(ToolGestureCharacterizationGtk, ofEveryTool) {
    for (const Case& c: CASES) {
        for (size_t i = 0; i < SCENARIO_NAMES.size(); ++i) {
            SCOPED_TRACE(std::string(c.name) + " " + SCENARIO_NAMES[i]);
            const std::string actual = run(c, static_cast<Scenario>(i));
            EXPECT_EQ(actual, c.expected[i]);
        }
    }
}

/// What a hovering tool marks: the element it would delete or select, or the shape a new line would bind to
TEST_F(ToolGestureCharacterizationGtk, hoverFeedback) {
    setUp();
    addStroke(200);
    ToolHandler* tools = control->getToolHandler();
    choose(TOOL_SHAPE);
    tools->setShapeKind(ShapeToolKind::Rectangle);
    view->onButtonPressEvent(pos(100, 300));
    view->onMotionNotifyEvent(pos(200, 380));
    view->onButtonReleaseEvent(pos(200, 380));
    ASSERT_EQ(elementCount(), 2U);

    auto at = [&](double x, double y) {
        view->clearHover();
        view->updateHover(pos(x, y));
        return PageViewTestPeer::hover(view);
    };
    auto both = [&] { return at(120, 200) + "," + at(150, 299); };  // on the stroke, at the rectangle's edge
    std::string actual;
    choose(TOOL_PEN);
    actual += "pen=" + both();
    choose(TOOL_SMART_SELECT);
    actual += " smart=" + both();
    choose(TOOL_ERASER);
    tools->setEraserType(ERASER_TYPE_DEFAULT);
    actual += " eraser=" + both();
    tools->setEraserType(ERASER_TYPE_DELETE_STROKE);
    actual += " deleting=" + both();
    tools->setEraserType(ERASER_TYPE_WHITEOUT);
    actual += " whiteout=" + both();
    choose(TOOL_SHAPE);
    actual += " rectangle=" + both();
    tools->setShapeKind(ShapeToolKind::Line);
    actual += " line=" + both();
    tools->setShapeKind(ShapeToolKind::Arrow);
    actual += " arrow=" + both();
    EXPECT_EQ(actual, "pen=, smart=element,element "
                      "eraser=, deleting=element,element "
                      "whiteout=, rectangle=, "
                      "line=,bind arrow=,bind");
    tearDown();
}

/// A spline lives over several presses: how it goes on and how it ends
TEST_F(ToolGestureCharacterizationGtk, splineOverSeveralPresses) {
    auto click = [&](double x, double y) {
        view->onButtonPressEvent(pos(x, y));
        view->onButtonReleaseEvent(pos(x, y));
    };
    auto run = [&](const std::function<void()>& end) {
        setUp();
        ToolHandler* tools = control->getToolHandler();
        choose(TOOL_HIGHLIGHTER);
        tools->setDrawingType(DRAWING_TYPE_SPLINE);
        choose(TOOL_PEN);
        tools->setDrawingType(DRAWING_TYPE_SPLINE);
        click(100, 300);
        click(200, 300);
        end();
        pump();
        std::string result = elements() + " g=" + PageViewTestPeer::gesture(view, control.get());
        int steps = 0;
        while (control->getUndoRedoHandler()->canUndo() && steps < 10) {
            control->getUndoRedoHandler()->undo();
            ++steps;
        }
        result += " u=" + std::to_string(steps);
        tearDown();
        return result;
    };
    std::string actual;
    actual += "open=" + run([] {});
    actual += "; doublePress=" + run([&] {
                  view->onButtonPressEvent(pos(300, 350));
                  view->onButtonDoublePressEvent(pos(300, 350));
                  view->onButtonReleaseEvent(pos(300, 350));
              });
    actual += "; escape=" + run([&] { key(GDK_KEY_Escape); });
    actual += "; closed=" + run([&] {
                  click(200, 400);
                  click(100, 300);
              });
    actual += "; backspace=" + run([&] {
                  key(GDK_KEY_BackSpace);
                  key(GDK_KEY_Escape);
              });
    actual += "; tap=" + run([&] { view->onTapEvent(pos(300, 350)); });
    actual += "; cancelledPoint=" + run([&] {
                  view->onButtonPressEvent(pos(300, 350));
                  view->onSequenceCancelEvent(device);
              });
    actual += "; toolChange=" + run([&] { choose(TOOL_HAND); });
    actual += "; abandoned=" + run([&] { view->abandonGesture(); });
    actual += "; highlighterGoesOn=" + run([&] {
                  control->getToolHandler()->pointActiveToolToToolType(TOOL_HIGHLIGHTER);
                  control->getToolHandler()->fireToolChanged();
                  click(300, 350);
              });
    actual += "; buttonEraser=" + run([&] {
                  control->getToolHandler()->pointActiveToolToToolType(TOOL_ERASER);
                  control->getToolHandler()->fireToolChanged();
                  click(400, 450);
              });
    EXPECT_EQ(actual, "open= g=spline u=0; "
                      "doublePress=p g= u=1; "
                      "escape=p g= u=1; "
                      "closed=p g= u=1; "
                      "backspace= g= u=0; "
                      "tap= g=spline u=0; "
                      "cancelledPoint= g=spline u=0; "
                      "toolChange=p g= u=1; "
                      "abandoned= g=spline u=0; "
                      "highlighterGoesOn= g=spline u=0; "
                      "buttonEraser=p g= u=1");
}

/// Shift draws a straight line, Shift+click connects to the last one, and the recognizer makes shapes of pen strokes
TEST_F(ToolGestureCharacterizationGtk, linesAndRecognizedShapes) {
    auto drag = [&](double x1, double y1, double x2, double y2, GdkModifierType state = GdkModifierType(0)) {
        view->onButtonPressEvent(pos(x1, y1, state));
        for (int i = 1; i <= 20; ++i) {
            view->onMotionNotifyEvent(pos(x1 + (x2 - x1) * i / 20, y1 + (y2 - y1) * i / 20, state));
        }
        view->onButtonReleaseEvent(pos(x2, y2, state));
    };
    auto lastStroke = [&] {
        const auto all = page->getSelectedLayer()->getElementsView();
        const auto* e = *all.rbegin();
        if (e->getType() != ELEMENT_STROKE) {
            return std::string("shape");
        }
        const auto* stroke = static_cast<const Stroke*>(e);
        const Point first = stroke->getPoint(0);
        const Point last = stroke->getPoint(stroke->getPointCount() - 1);
        auto at = [](const Point& p) {
            return std::to_string(static_cast<int>(p.x)) + "," + std::to_string(static_cast<int>(p.y));
        };
        return std::string(stroke->getPointCount() == 2 ? "2points" : "path") + "@" + at(first) + "-" + at(last);
    };
    std::string actual;
    setUp();
    ToolHandler* tools = control->getToolHandler();
    control->getSettings()->setStrokeRecognizerMinSize(10);
    for (ToolType type: {TOOL_PEN, TOOL_HIGHLIGHTER, TOOL_ERASER}) {
        choose(type);
        if (type == TOOL_ERASER) {
            tools->setEraserType(ERASER_TYPE_WHITEOUT);
        }
        drag(100, 300, 200, 330, GDK_SHIFT_MASK);
        actual += " shift=" + lastStroke();
        drag(100, 400, 200, 400);
        view->onButtonPressEvent(pos(300, 450, GDK_SHIFT_MASK));
        view->onButtonReleaseEvent(pos(300, 450, GDK_SHIFT_MASK));
        actual += " click=" + lastStroke();
    }
    for (ToolType type: {TOOL_PEN, TOOL_HIGHLIGHTER}) {
        choose(type);
        tools->setDrawingType(DRAWING_TYPE_SHAPE_RECOGNIZER);
        control->getSettings()->setStrokeRecognizerMinSize(10);
        drag(100, 500, 400, 500);
        actual += " recognized=" + lastStroke() + ":" + elements().back();
    }
    EXPECT_EQ(actual, " shift=path@100,300-200,300 click=2points@200,400-300,450"
                      " shift=path@300,450-200,450 click=2points@200,400-300,450"
                      " shift=path@300,450-200,450 click=2points@300,450-300,450"
                      " recognized=shape:S recognized=2points@100,500-400,500:h");
    tearDown();
}

/// Both corners of a low shape may snap to the same ruled line: it keeps its height then
TEST_F(ToolGestureCharacterizationGtk, snappingDoesNotPressARecognizedShapeFlat) {
    setUp();
    Settings* settings = control->getSettings();
    settings->setSnapRecognizedShapesEnabled(true);
    settings->setSnapGrid(true);
    settings->setSnapGridTolerance(1);
    settings->setStrokeRecognizerMinSize(10);
    edit([&](const DocumentWrite& write) { page->setBackgroundType(write, PageType("ruled", "r1=240")); });
    choose(TOOL_PEN);
    control->getToolHandler()->setDrawingType(DRAWING_TYPE_SHAPE_RECOGNIZER);

    // A rectangle from (100, 40) to (250, 130): the line at 80 is the nearest one of its upper and its lower edge
    const std::vector<std::pair<double, double>> corners{{100, 40}, {250, 40}, {250, 130}, {100, 130}, {100, 40}};
    view->onButtonPressEvent(pos(100, 40));
    for (size_t i = 1; i < corners.size(); ++i) {
        for (int step = 1; step <= 20; ++step) {
            view->onMotionNotifyEvent(
                    pos(corners[i - 1].first + (corners[i].first - corners[i - 1].first) * step / 20,
                        corners[i - 1].second + (corners[i].second - corners[i - 1].second) * step / 20));
        }
    }
    view->onButtonReleaseEvent(pos(100, 40));
    pump();

    ASSERT_EQ(elementCount(), 1U);
    const Element* e = *page->getSelectedLayer()->getElementsView().begin();
    ASSERT_NE(e->getType(), ELEMENT_STROKE) << "recognized as a shape";
    EXPECT_NEAR(e->getSnappedBounds().height, 90, 3);
    tearDown();
}

/// A press of the Play Object tool plays the recording under the pointer, and says so if it cannot
TEST_F(ToolGestureCharacterizationGtk, playObjectPlaysTheRecordingUnderThePointer) {
    setUp();
    addStroke(200)->setAudioFilename("no-such-recording.ogg");
    choose(TOOL_PLAY_OBJECT);
    std::vector<std::string> warnings;
    const guint handler = g_log_set_handler(
            "xopp", G_LOG_LEVEL_WARNING,
            [](const char*, GLogLevelFlags, const char* message, gpointer out) {
                static_cast<std::vector<std::string>*>(out)->emplace_back(message);
            },
            &warnings);
    view->onButtonPressEvent(pos(60, 200));
    g_log_remove_handler("xopp", handler);
    int failed = 0;
    for (const auto& w: warnings) {
        // The file cannot be read, or this computer has no audio at all
        failed += w.find("no-such-recording") != std::string::npos || w.find("Audio ") != std::string::npos ? 1 : 0;
    }
    EXPECT_GE(failed, 1);
    view->onButtonReleaseEvent(pos(60, 200));
    pump();
    tearDown();
}

}  // namespace
