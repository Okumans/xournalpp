/*
 * Xournal++
 *
 * The tool and style commands without a window
 *
 * @license GNU GPLv2 or later
 */

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

#include <glib.h>
#include <gtest/gtest.h>

#include "control/ToolHandler.h"
#include "control/events/AppEvents.h"
#include "control/settings/Settings.h"
#include "control/toolstyle/StyleController.h"
#include "control/toolstyle/StyleDialogs.h"
#include "control/toolstyle/ToolController.h"
#include "control/toolstyle/ToolUi.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/LineStyle.h"
#include "model/StrokeStyle.h"
#include "undo/UndoRedoHandler.h"

#include "filesystem.h"

namespace {

/// A window with actions and a canvas on which nothing is selected or typed. Remembers what it is told
class FakeToolUi final: public ToolUi {
public:
    bool hasActions() const override { return true; }
    void setActionVariant(Action action, GVariant* state) override {
        g_variant_ref_sink(state);
        gchar* text = g_variant_print(state, false);
        states[action] = text;
        g_free(text);
        g_variant_unref(state);
    }
    void setActionEnabled(Action action, bool enabled) override { this->enabled[action] = enabled; }
    void updateToolStatus() override { ++statusUpdates; }
    void updateStyleBars() override { ++styleBarUpdates; }
    void updateCursor() override { ++cursorUpdates; }
    bool hasCanvas() const override { return true; }
    EditSelection* selection() const override { return nullptr; }
    TextEditor* textEditor() const override { return nullptr; }
    void clearSelection() override { calls.emplace_back("clearSelection"); }
    void clearSelectionEndText() override { calls.emplace_back("clearSelectionEndText"); }
    void selectElement(const PageRef&, Layer*, Element*) override { calls.emplace_back("selectElement"); }
    void cancelToolInput() override { calls.emplace_back("cancelToolInput"); }
    void dropGesturesOf(const xoj::canvastool::CanvasTool&) override { calls.emplace_back("dropGestures"); }
    void endTextAllPages() override { calls.emplace_back("endText"); }
    void endLinkAllPages() override { calls.emplace_back("endLink"); }
    void endSplineAllPages() override { calls.emplace_back("endSpline"); }
    void resetShapeRecognizers() override { calls.emplace_back("resetRecognizers"); }
    void reorderSelection(xoj::stylebar::OrderChange) override { calls.emplace_back("reorder"); }
    xoj::align::AlignOffer alignOffer() const override { return {}; }
    void align(const xoj::align::AlignCommand&) override { calls.emplace_back("align"); }
    void reselect() override { calls.emplace_back("reselect"); }
    void showError(const std::string&) override { calls.emplace_back("error"); }
    void recolorLater(const PageRef&, std::vector<const Element*>, Color,
                      xoj::util::GObjectSPtr<GCancellable>) override {
        calls.emplace_back("recolor");
    }

    std::map<Action, std::string> states;
    std::map<Action, bool> enabled;
    std::vector<std::string> calls;
    int statusUpdates = 0;
    int styleBarUpdates = 0;
    int cursorUpdates = 0;
};

using Calls = std::vector<std::string>;

class ToolStyleTest: public testing::Test {
protected:
    ToolStyleTest() {
        tools.setListeners(toolController, style);
        ui.calls.clear();
    }
    ~ToolStyleTest() override {
        std::error_code ec;
        std::filesystem::remove_all(folder, ec);
    }

    static std::filesystem::path makeFolder() {
        gchar* dir = g_dir_make_tmp("xournalpp-tool-style-XXXXXX", nullptr);
        std::filesystem::path folder(dir);
        g_free(dir);
        return folder;
    }

    std::filesystem::path folder = makeFolder();
    Settings settings{folder / "settings.xml"};
    ToolHandler tools{&settings};
    DocumentHandler handler;
    Document doc{&handler};
    UndoRedoHandler undoRedo{doc, nullptr};
    xoj::events::AppEvents events{xoj::events::AppEvents::Host{
            [] { return false; }, [](std::function<void()> fn) { fn(); }, [] { return false; }}};
    FakeToolUi ui;
    StyleController style{tools, settings, undoRedo, ui, [this](ToolType t) { toolController.selectTool(t); }};
    ToolController toolController{tools, settings, events, style, ui};
};

}  // namespace

TEST_F(ToolStyleTest, anotherToolEndsWhatIsGoingOnAndShowsItsSettings) {
    toolController.selectTool(TOOL_ERASER);

    EXPECT_EQ(tools.getToolType(), TOOL_ERASER);
    EXPECT_EQ(ui.states.at(Action::SELECT_TOOL), std::to_string(static_cast<int>(TOOL_ERASER)));
    EXPECT_TRUE(ui.enabled.at(Action::TOOL_SIZE));
    EXPECT_FALSE(ui.enabled.at(Action::TOOL_COLOR));
    EXPECT_FALSE(ui.enabled.at(Action::TEXT_BOLD));
    // The gesture is dropped before the tool changes, then what the new tool does not go on with
    EXPECT_EQ(ui.calls, (Calls{"cancelToolInput", "endText", "endLink", "endSpline", "resetRecognizers"}));
    EXPECT_GT(ui.statusUpdates, 0);
    EXPECT_GT(ui.styleBarUpdates, 0);
}

TEST_F(ToolStyleTest, anotherDrawingModeEndsTheSplines) {
    toolController.selectTool(TOOL_PEN);
    toolController.setToolDrawingType(DRAWING_TYPE_SPLINE);
    ui.calls.clear();

    toolController.setToolDrawingType(DRAWING_TYPE_DEFAULT);

    EXPECT_EQ(ui.calls, (Calls{"cancelToolInput", "endSpline"}));
    EXPECT_EQ(ui.states.at(Action::TOOL_DRAW_SPLINE), "false");

    ui.calls.clear();
    toolController.setToolDrawingType(DRAWING_TYPE_DEFAULT);
    EXPECT_TRUE(ui.calls.empty());
}

TEST_F(ToolStyleTest, theShapeToolShowsItsKind) {
    toolController.selectShapeTool(ShapeToolKind::Ellipse);

    EXPECT_EQ(tools.getToolType(), TOOL_SHAPE);
    EXPECT_EQ(ui.states.at(Action::TOOL_DRAW_ELLIPSE), "true");
    EXPECT_EQ(ui.states.at(Action::TOOL_DRAW_RECTANGLE), "false");
}

TEST_F(ToolStyleTest, aLineStyleSelectsThePenIfAnotherToolIsInUse) {
    toolController.selectTool(TOOL_ERASER);

    style.setLineStyle("dash");

    EXPECT_EQ(tools.getToolType(), TOOL_PEN);
    EXPECT_EQ(StrokeStyle::formatStyle(tools.getTool(TOOL_PEN).getLineStyle()), "dash");
    EXPECT_EQ(ui.states.at(Action::TOOL_PEN_LINE_STYLE), "'dash'");
    EXPECT_FALSE(undoRedo.canUndo());
}

TEST_F(ToolStyleTest, anEraserTypeSelectsTheEraser) {
    toolController.selectTool(TOOL_PEN);

    style.setEraserType(ERASER_TYPE_WHITEOUT);

    EXPECT_EQ(tools.getToolType(), TOOL_ERASER);
    EXPECT_EQ(tools.getEraserType(), ERASER_TYPE_WHITEOUT);
}

TEST_F(ToolStyleTest, sizeFillAndOpacityChangeTheToolAndItsActions) {
    toolController.selectTool(TOOL_PEN);

    style.setToolSize(TOOL_SIZE_THICK);
    style.setFill(true);
    const int before = ui.styleBarUpdates;
    style.setOpacity(64, OPACITY_FILL_PEN);

    EXPECT_EQ(tools.getPenSize(), TOOL_SIZE_THICK);
    EXPECT_EQ(ui.states.at(Action::TOOL_PEN_SIZE), ui.states.at(Action::TOOL_SIZE));
    EXPECT_EQ(ui.states.at(Action::TOOL_PEN_FILL), "true");
    EXPECT_EQ(tools.getPenFill(), 64);
    EXPECT_GT(ui.styleBarUpdates, before);
    EXPECT_FALSE(undoRedo.canUndo());
}

TEST_F(ToolStyleTest, theDialogsDoNothingWithoutAWindow) {
    bool askedForActions = false;
    StyleDialogs dialogs(StyleDialogs::Host{[]() -> MainWindow* { return nullptr; },
                                            [&]() -> ActionDatabase* {
                                                askedForActions = true;
                                                return nullptr;
                                            }},
                         nullptr, tools, settings, style);

    dialogs.showFontDialog();
    dialogs.showColorChooserDialog();
    dialogs.beginColorPick();
    dialogs.cancel();

    EXPECT_FALSE(askedForActions);
}
