/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * Applying shape style row edits to a selection (one undo step) and to the Shape tool
 *
 * @license GNU GPLv2 or later
 */

#include <filesystem>  // for path
#include <memory>      // for unique_ptr, make_unique, make_shared
#include <optional>    // for optional
#include <stdexcept>   // for runtime_error
#include <utility>     // for move
#include <vector>      // for vector

#include <config-test.h>
#include <glib.h>
#include <gtest/gtest.h>

#include "control/Control.h"
#include "control/ShapeToolKind.h"
#include "control/Tool.h"
#include "control/ToolEnums.h"
#include "control/ToolHandler.h"
#include "control/settings/Settings.h"
#include "control/shapestyle/ShapeStyleController.h"
#include "control/shapestyle/ShapeStyleModel.h"
#include "control/tools/EditSelectionContents.h"
#include "gui/GladeSearchpath.h"
#include "model/Element.h"
#include "model/Layer.h"
#include "model/PageRef.h"
#include "model/Point.h"
#include "model/Shape.h"
#include "model/ShapeTypes.h"
#include "model/Stroke.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "undo/UndoAction.h"
#include "util/Color.h"
#include "util/Rectangle.h"

#include "filesystem.h"

using namespace xoj::shapestyle;

namespace {

class StubToolListener: public ToolListener {
public:
    void toolColorChanged() override { colorChanges++; }
    void changeColorOfSelection() override { selectionRecolours++; }
    void toolSizeChanged() override {}
    void toolFillChanged() override {}
    void toolLineStyleChanged() override {}
    void eraserTypeChanged() override {}
    void toolChanged() override {}
    void toolShapeSettingsChanged() override {}
    int colorChanges = 0;
    int selectionRecolours = 0;
};

class ShapeStyleApply: public ::testing::Test {
protected:
    void SetUp() override {
        GladeSearchpath paths;
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        control = std::make_unique<Control>(nullptr, &paths);
        page = std::make_shared<XojPage>(595.0, 842.0);
        layer = page->getSelectedLayer();
    }

    static std::unique_ptr<Shape> makeRect(Color color = Color(0xff000000U), ShapeStyle style = {}) {
        return Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 80, 40, 0}, color, style);
    }

    static std::unique_ptr<Stroke> makeStroke() {
        auto s = std::make_unique<Stroke>();
        s->setToolType(StrokeTool::PEN);
        s->setWidth(1.41);
        s->setColor(Color(0xff000000U));
        s->addPoint(Point(10, 10));
        s->addPoint(Point(60, 40));
        return s;
    }

    std::unique_ptr<EditSelectionContents> select(std::vector<std::unique_ptr<Element>> elements) {
        auto contents = std::make_unique<EditSelectionContents>(xoj::util::Rectangle<double>{0, 0, 200, 200},
                                                                xoj::util::Rectangle<double>{0, 0, 200, 200}, page,
                                                                layer, nullptr);
        Element::Index order = 0;
        for (auto& e: elements) {
            contents->addElement(std::move(e), order++);
        }
        return contents;
    }

    std::unique_ptr<Control> control;
    PageRef page;
    Layer* layer = nullptr;
};

/// A Settings object backed by a temporary file, for a ToolHandler of its own
class TmpSettings {
public:
    TmpSettings(): folder(makeFolder()), settings(folder / "settings.xml") {}
    ~TmpSettings() { std::filesystem::remove_all(folder); }

    static std::filesystem::path makeFolder() {
        auto* dir = g_dir_make_tmp("xournalpp-shape-apply-XXXXXX", nullptr);
        std::filesystem::path folder(dir);
        g_free(dir);
        return folder;
    }

    std::filesystem::path folder;
    Settings settings;
};

}  // namespace

TEST_F(ShapeStyleApply, MixedSelectionChangesOnlyShapes) {
    auto shape = makeRect();
    auto stroke = makeStroke();
    auto text = std::make_unique<Text>();
    text->setColor(Color(0xff00ff00U));
    Shape* sh = shape.get();
    Stroke* s = stroke.get();
    Text* t = text.get();

    std::vector<std::unique_ptr<Element>> elements;
    elements.push_back(std::move(shape));
    elements.push_back(std::move(stroke));
    elements.push_back(std::move(text));
    auto contents = select(std::move(elements));

    ShapeStyleEdit edit;
    edit.color = Color(0xffff0000U);
    edit.width = 5.0;
    auto undo = contents->applyShapeStyleEdit(edit);
    ASSERT_TRUE(undo);

    EXPECT_EQ(sh->getColor(), Color(0xffff0000U));
    EXPECT_DOUBLE_EQ(sh->getStyle().width, 5.0);
    EXPECT_EQ(s->getColor(), Color(0xff000000U));
    EXPECT_DOUBLE_EQ(s->getWidth(), 1.41);
    EXPECT_EQ(t->getColor(), Color(0xff00ff00U));
}

TEST_F(ShapeStyleApply, OneUndoRestoresEveryShape) {
    ShapeStyle styleA;
    styleA.width = 3.0;
    styleA.fill = Color(0x80112233U);
    auto a = makeRect(Color(0xff112233U), styleA);
    auto b = makeRect(Color(0xff445566U));
    Shape* pa = a.get();
    Shape* pb = b.get();
    const ShapeLook lookA{pa->getColor(), pa->getStyle()};
    const ShapeLook lookB{pb->getColor(), pb->getStyle()};

    std::vector<std::unique_ptr<Element>> elements;
    elements.push_back(std::move(a));
    elements.push_back(std::move(b));
    auto contents = select(std::move(elements));

    ShapeStyleEdit edit;
    edit.color = Color(0xffff0000U);
    edit.opacity = 0.5;
    auto undo = contents->applyShapeStyleEdit(edit);
    ASSERT_TRUE(undo);

    const ShapeLook afterA{pa->getColor(), pa->getStyle()};
    const ShapeLook afterB{pb->getColor(), pb->getStyle()};
    EXPECT_EQ(afterA.color, Color(0xffff0000U));
    EXPECT_EQ(afterB.color, Color(0xffff0000U));
    EXPECT_DOUBLE_EQ(afterA.style.opacity, 0.5);
    EXPECT_DOUBLE_EQ(afterB.style.opacity, 0.5);
    // The fields not in the edit stay
    EXPECT_DOUBLE_EQ(afterA.style.width, 3.0);
    EXPECT_EQ(afterA.style.fill, styleA.fill);

    EXPECT_TRUE(undo->undo(control.get()));
    EXPECT_EQ((ShapeLook{pa->getColor(), pa->getStyle()}), lookA);
    EXPECT_EQ((ShapeLook{pb->getColor(), pb->getStyle()}), lookB);

    EXPECT_TRUE(undo->redo(control.get()));
    EXPECT_EQ((ShapeLook{pa->getColor(), pa->getStyle()}), afterA);
    EXPECT_EQ((ShapeLook{pb->getColor(), pb->getStyle()}), afterB);
}

TEST_F(ShapeStyleApply, NoChangeNoUndo) {
    ShapeStyle style;
    style.width = 3.0;
    auto shape = makeRect(Color(0xff112233U), style);
    Shape* sh = shape.get();
    std::vector<std::unique_ptr<Element>> elements;
    elements.push_back(std::move(shape));
    auto contents = select(std::move(elements));

    ShapeStyleEdit same;
    same.color = sh->getColor();
    same.width = 3.0;
    same.opacity = 1.0;
    EXPECT_FALSE(contents->applyShapeStyleEdit(same));

    // A field that does not apply to the kind is no change either
    ShapeStyleEdit heads;
    heads.startHead = ArrowHead::Dot;
    EXPECT_FALSE(contents->applyShapeStyleEdit(heads));

    EXPECT_FALSE(contents->applyShapeStyleEdit(ShapeStyleEdit{}));
}

TEST_F(ShapeStyleApply, EditGrowsWhatTheSelectionFrameMustContain) {
    // A horizontal line: its end head and a thicker stroke stick out of the box the selection was created with
    auto line = Shape::makeLinear(ShapeKind::Line, {{100, 100}, {200, 100}}, Color(0xff000000U), ShapeStyle{});
    Shape* sh = line.get();
    const auto before = sh->getSelectionBounds();

    std::vector<std::unique_ptr<Element>> elements;
    elements.push_back(std::move(line));
    auto contents = select(std::move(elements));

    ShapeStyleEdit edit;
    edit.endHead = ArrowHead::Arrow;
    edit.width = 6.0;
    ASSERT_TRUE(contents->applyShapeStyleEdit(edit));

    const auto after = sh->getSelectionBounds();
    EXPECT_GT(after.height, before.height);
    EXPECT_GE(after.width, before.width);
    EXPECT_LE(after.x, before.x);
    // Which is why EditSelection callers rebuild the frame from these bounds
    const auto box = sh->getBoundingBox();
    EXPECT_LE(after.x, box.x);
    EXPECT_LE(after.y, box.y);
    EXPECT_GE(after.x + after.width, box.x + box.width);
    EXPECT_GE(after.y + after.height, box.y + box.height);
}

TEST(ShapeStyleApplyTool, ToolModeEditsShapeToolOnly) {
    TmpSettings tmp;
    StubToolListener listener;
    ToolHandler tools(&listener, &tmp.settings);
    tools.selectTool(TOOL_SHAPE);
    const Color penColor = tools.getTool(TOOL_PEN).getColor();

    ShapeStyleEdit edit;
    edit.color = Color(0xff0000ffU);
    edit.opacity = 0.5;
    edit.corners = ShapeCorners::Sharp;
    tools.applyShapeStyleEdit(edit);

    EXPECT_EQ(tools.getTool(TOOL_SHAPE).getColor().red, 0x00);
    EXPECT_EQ(tools.getTool(TOOL_SHAPE).getColor().blue, 0xff);
    EXPECT_DOUBLE_EQ(tools.getShapeOpacity(), 0.5);
    EXPECT_EQ(tools.getShapeCorners(), ShapeCorners::Sharp);
    EXPECT_EQ(tools.getTool(TOOL_PEN).getColor(), penColor);
    // The colour of the tool does not recolour the selection
    EXPECT_EQ(listener.selectionRecolours, 0);
    EXPECT_GT(listener.colorChanges, 0);
}

TEST(ShapeStyleApplyTool, ToolModeWidthPicksPreset) {
    TmpSettings tmp;
    StubToolListener listener;
    ToolHandler tools(&listener, &tmp.settings);
    tools.selectTool(TOOL_SHAPE);
    const Tool& shape = tools.getTool(TOOL_SHAPE);

    ShapeStyleEdit thick;
    thick.width = shape.getThickness(TOOL_SIZE_THICK);
    tools.applyShapeStyleEdit(thick);
    EXPECT_EQ(shape.getSize(), TOOL_SIZE_THICK);
    EXPECT_DOUBLE_EQ(tools.currentShapeStyle().width, shape.getThickness(TOOL_SIZE_THICK));

    // A width that matches no preset is ignored
    ShapeStyleEdit odd;
    odd.width = 123.456;
    tools.applyShapeStyleEdit(odd);
    EXPECT_EQ(shape.getSize(), TOOL_SIZE_THICK);
}

TEST(ShapeStyleApplyTool, ToolModeFillAndHeads) {
    TmpSettings tmp;
    StubToolListener listener;
    ToolHandler tools(&listener, &tmp.settings);
    tools.selectTool(TOOL_SHAPE);
    tools.setShapeKind(ShapeToolKind::Arrow);

    ShapeStyleEdit edit;
    edit.fill = std::optional<Color>(Color(0x80ff8800U));
    edit.endHead = ArrowHead::Triangle;
    tools.applyShapeStyleEdit(edit);

    ShapeStyle style = tools.currentShapeStyle();
    ASSERT_TRUE(style.fill.has_value());
    EXPECT_EQ(style.fill->alpha, 0x80);
    EXPECT_EQ(style.fill->red, 0xff);
    EXPECT_EQ(style.endHead, ArrowHead::Triangle);
    EXPECT_EQ(style.startHead, ArrowHead::None);

    ShapeStyleEdit noFill;
    noFill.fill = std::optional<Color>();
    tools.applyShapeStyleEdit(noFill);
    EXPECT_FALSE(tools.currentShapeStyle().fill.has_value());
}

TEST(ShapeStyleApplyTool, ToolModeEditsTheToolbarShapeToolNotTheActiveButtonTool) {
    TmpSettings tmp;
    StubToolListener listener;
    ToolHandler tools(&listener, &tmp.settings);
    tools.selectTool(TOOL_SHAPE);
    tools.resetButtonTool(TOOL_SHAPE, Button::BUTTON_STYLUS_ONE);
    ASSERT_TRUE(tools.pointActiveToolToButtonTool(Button::BUTTON_STYLUS_ONE));
    ASSERT_NE(tools.getActiveTool(), &tools.getTool(TOOL_SHAPE));
    ASSERT_EQ(tools.getToolType(), TOOL_SHAPE);

    ShapeStyleEdit edit;
    edit.opacity = 0.3;
    edit.corners = ShapeCorners::Sharp;
    edit.color = Color(0xff00ff00U);
    tools.applyShapeStyleEdit(edit);

    const Tool& toolbar = tools.getTool(TOOL_SHAPE);
    const ShapeStyle style = tools.toolbarShapeStyle();
    EXPECT_DOUBLE_EQ(style.opacity, 0.3);
    EXPECT_EQ(style.corners, ShapeCorners::Sharp);
    EXPECT_EQ(toolbar.getColor().green, 0xff);
    // The button tool's own settings (what the active tool draws) did not change
    EXPECT_DOUBLE_EQ(tools.currentShapeStyle().opacity, 1.0);
    EXPECT_EQ(tools.currentShapeStyle().corners, ShapeCorners::Round);
}

TEST(ShapeStyleApplyTool, ToolbarToolTypeIgnoresTheActiveTool) {
    TmpSettings tmp;
    StubToolListener listener;
    ToolHandler tools(&listener, &tmp.settings);
    tools.selectTool(TOOL_SHAPE);
    EXPECT_EQ(tools.getToolbarToolType(), TOOL_SHAPE);

    ASSERT_TRUE(tools.pointActiveToolToToolType(TOOL_HAND));
    EXPECT_EQ(tools.getToolType(), TOOL_HAND);
    EXPECT_EQ(tools.getToolbarToolType(), TOOL_SHAPE);

    ASSERT_TRUE(tools.pointActiveToolToToolbarTool());
    tools.selectTool(TOOL_PEN);
    EXPECT_EQ(tools.getToolbarToolType(), TOOL_PEN);
}

TEST(ShapeStyleApplyTool, ButtonCopyTakesHeadAndOpacity) {
    TmpSettings tmp;
    StubToolListener listener;
    ToolHandler tools(&listener, &tmp.settings);
    tools.selectTool(TOOL_SHAPE);
    tools.setShapeHeadStyle(ArrowHead::Triangle);
    tools.setShapeOpacity(0.4);
    tools.resetButtonTool(TOOL_SHAPE, Button::BUTTON_STYLUS_ONE);

    // The copy made by resetButtonTool is overwritten by the toolbar tool's settings
    tools.setShapeHeadStyle(ArrowHead::Dot);
    tools.setShapeOpacity(0.7);
    tools.setButtonShapeSettings(Button::BUTTON_STYLUS_ONE);

    ASSERT_TRUE(tools.pointActiveToolToButtonTool(Button::BUTTON_STYLUS_ONE));
    ASSERT_NE(tools.getActiveTool(), &tools.getTool(TOOL_SHAPE));
    // currentShapeStyle() reads the active (button) tool; the kind has to have heads for them to show
    tools.setShapeKind(ShapeToolKind::Arrow);
    EXPECT_EQ(tools.currentShapeStyle().endHead, ArrowHead::Dot);
    EXPECT_DOUBLE_EQ(tools.currentShapeStyle().opacity, 0.7);
}

TEST(ShapeStyleApplyTool, FillOpacityEditKeepsTheFillFollowingTheToolColour) {
    TmpSettings tmp;
    StubToolListener listener;
    ToolHandler tools(&listener, &tmp.settings);
    tools.selectTool(TOOL_SHAPE);

    // A fill in the tool colour (no fill colour of its own)
    Tool& shape = tools.getTool(TOOL_SHAPE);
    shape.setFill(true);
    shape.setFillAlpha(100);
    ASSERT_FALSE(tools.getShapeFillColor().has_value());

    ShapeStyleEdit opacity;
    opacity.fillAlpha = 200;
    tools.applyShapeStyleEdit(opacity);
    EXPECT_EQ(shape.getFillAlpha(), 200);
    EXPECT_FALSE(tools.getShapeFillColor().has_value());

    // A later stroke colour change still recolours the fill
    ShapeStyleEdit recolour;
    recolour.color = Color(0xff0000ffU);
    tools.applyShapeStyleEdit(recolour);
    const ShapeStyle style = tools.currentShapeStyle();
    ASSERT_TRUE(style.fill.has_value());
    EXPECT_EQ(style.fill->blue, 0xff);
    EXPECT_EQ(style.fill->alpha, 200);
}

TEST(ShapeStyleApplyTool, FillOpacityEditWithoutFillOnlyStoresTheOpacity) {
    TmpSettings tmp;
    StubToolListener listener;
    ToolHandler tools(&listener, &tmp.settings);
    tools.selectTool(TOOL_SHAPE);
    Tool& shape = tools.getTool(TOOL_SHAPE);
    shape.setFill(false);

    ShapeStyleEdit opacity;
    opacity.fillAlpha = 77;
    tools.applyShapeStyleEdit(opacity);
    EXPECT_FALSE(shape.getFill());
    EXPECT_EQ(shape.getFillAlpha(), 77);
    EXPECT_FALSE(tools.getShapeFillColor().has_value());
    EXPECT_FALSE(tools.currentShapeStyle().fill.has_value());
}

TEST(ShapeStyleApplyModel, FillOpacityEditIsAlphaOnlyAndNeedsAFill) {
    ShapeLook withFill;
    withFill.color = Color(0xff112233U);
    withFill.style.fill = Color(0x80445566U);
    ShapeStyleEdit edit;
    edit.fillAlpha = 0x20;

    const ShapeLook out = applyEdit(ShapeKind::Rectangle, withFill, edit);
    ASSERT_TRUE(out.style.fill.has_value());
    EXPECT_EQ(out.style.fill->alpha, 0x20);
    EXPECT_EQ(out.style.fill->red, 0x44);
    EXPECT_EQ(out.style.fill->green, 0x55);
    EXPECT_EQ(out.style.fill->blue, 0x66);

    ShapeLook noFill;
    noFill.color = Color(0xff112233U);
    EXPECT_FALSE(applyEdit(ShapeKind::Rectangle, noFill, edit).style.fill.has_value());
}

TEST_F(ShapeStyleApply, ControllerModeFollowsTheToolbarToolNotTheActiveTool) {
    auto* controller = control->getShapeStyleController();
    ASSERT_NE(controller, nullptr);
    ToolHandler* tools = control->getToolHandler();
    tools->selectTool(TOOL_SHAPE);
    ASSERT_EQ(controller->state().mode, RowMode::Tool);

    std::vector<RowMode> seen;
    controller->setStateListener([&] { seen.push_back(controller->state().mode); });

    // A middle-drag pan, the eraser tip, a drag in the margin: the active tool changes, then changes back
    // (Control::toolChanged needs a window; the GTK suite runs the real fireToolChanged)
    tools->pointActiveToolToToolType(TOOL_HAND);
    controller->notifyChanged();
    EXPECT_EQ(controller->state().mode, RowMode::Tool);
    tools->resetButtonTool(TOOL_ERASER, Button::BUTTON_ERASER);
    tools->pointActiveToolToButtonTool(Button::BUTTON_ERASER);
    controller->notifyChanged();
    EXPECT_EQ(controller->state().mode, RowMode::Tool);
    tools->pointActiveToolToToolbarTool();
    controller->notifyChanged();
    EXPECT_EQ(controller->state().mode, RowMode::Tool);

    EXPECT_EQ(seen.size(), 3U);
    for (RowMode mode: seen) {
        EXPECT_EQ(mode, RowMode::Tool);
    }

    // The tool settings it shows are the toolbar Shape tool's, whatever the active tool is
    tools->setShapeOpacity(0.5);
    tools->pointActiveToolToToolType(TOOL_HAND);
    ShapeStyleController::State st = controller->state();
    ASSERT_TRUE(st.summary.opacity.has_value());
    EXPECT_DOUBLE_EQ(*st.summary.opacity, 0.5);
    ShapeStyleEdit edit;
    edit.opacity = 0.25;
    controller->apply(edit);
    EXPECT_DOUBLE_EQ(tools->toolbarShapeStyle().opacity, 0.25);
}

TEST_F(ShapeStyleApply, ControllerStaysHiddenForAButtonMappedToTheShapeTool) {
    auto* controller = control->getShapeStyleController();
    ASSERT_NE(controller, nullptr);
    ToolHandler* tools = control->getToolHandler();
    tools->selectTool(TOOL_PEN);
    tools->resetButtonTool(TOOL_SHAPE, Button::BUTTON_STYLUS_ONE);

    tools->pointActiveToolToButtonTool(Button::BUTTON_STYLUS_ONE);
    ASSERT_EQ(tools->getToolType(), TOOL_SHAPE);
    EXPECT_EQ(controller->state().mode, RowMode::Hidden);
}

TEST_F(ShapeStyleApply, ControllerExposesTheToolFillOpacity) {
    auto* controller = control->getShapeStyleController();
    ASSERT_NE(controller, nullptr);
    ToolHandler* tools = control->getToolHandler();
    tools->selectTool(TOOL_SHAPE);
    tools->getTool(TOOL_SHAPE).setFill(false);
    tools->getTool(TOOL_SHAPE).setFillAlpha(33);

    ShapeStyleController::State st = controller->state();
    ASSERT_EQ(st.mode, RowMode::Tool);
    ASSERT_TRUE(st.toolFillAlpha.has_value());
    EXPECT_EQ(*st.toolFillAlpha, 33);
}

TEST_F(ShapeStyleApply, ControllerFollowsTheShapeTool) {
    auto* controller = control->getShapeStyleController();
    ASSERT_NE(controller, nullptr);
    int notifications = 0;
    controller->setStateListener([&] { notifications++; });

    ToolHandler* tools = control->getToolHandler();
    tools->selectTool(TOOL_PEN);
    EXPECT_EQ(controller->state().mode, RowMode::Hidden);

    tools->selectTool(TOOL_SHAPE);
    tools->setShapeKind(ShapeToolKind::Rectangle);
    ShapeStyleController::State st = controller->state();
    EXPECT_EQ(st.mode, RowMode::Tool);
    EXPECT_EQ(st.summary.count, 1U);
    EXPECT_TRUE(st.summary.allClosed);
    EXPECT_TRUE(st.summary.allCornered);
    EXPECT_FALSE(st.summary.allLinear);

    // A plain line has no head to choose, the arrows do
    tools->setShapeKind(ShapeToolKind::Line);
    st = controller->state();
    EXPECT_FALSE(st.summary.allClosed);
    EXPECT_FALSE(st.summary.allLinear);
    tools->setShapeKind(ShapeToolKind::Arrow);
    st = controller->state();
    EXPECT_TRUE(st.summary.allLinear);
    ASSERT_TRUE(st.toolHeadStyle.has_value());
    tools->setShapeKind(ShapeToolKind::DoubleArrow);
    EXPECT_TRUE(controller->state().summary.allLinear);

    EXPECT_GT(notifications, 0);

    ShapeStyleEdit edit;
    edit.opacity = 0.25;
    controller->apply(edit);
    EXPECT_DOUBLE_EQ(tools->getShapeOpacity(), 0.25);
    ASSERT_TRUE(controller->state().summary.opacity.has_value());
    EXPECT_DOUBLE_EQ(*controller->state().summary.opacity, 0.25);

    // Hidden: nothing happens
    tools->selectTool(TOOL_PEN);
    edit.opacity = 0.75;
    controller->apply(edit);
    EXPECT_DOUBLE_EQ(tools->getShapeOpacity(), 0.25);
}

TEST_F(ShapeStyleApply, NotificationRaisedByTheListenerIsDeliveredOnceAfterwards) {
    auto* controller = control->getShapeStyleController();
    ASSERT_NE(controller, nullptr);

    int calls = 0;
    controller->setStateListener([&] {
        calls++;
        // The listener refreshes something the state depends on, from inside every delivery
        controller->notifyChanged();
    });
    controller->notifyChanged();
    // Once for the notification, once more for the one raised meanwhile; the second one's own is not looped on
    EXPECT_EQ(calls, 2);

    // A listener that stays quiet is called once
    calls = 0;
    controller->setStateListener([&] { calls++; });
    controller->notifyChanged();
    EXPECT_EQ(calls, 1);
}

TEST_F(ShapeStyleApply, NotifyGuardSurvivesAThrowingListener) {
    auto* controller = control->getShapeStyleController();
    ASSERT_NE(controller, nullptr);

    int calls = 0;
    bool fail = true;
    controller->setStateListener([&] {
        calls++;
        if (fail) {
            throw std::runtime_error("listener failed");
        }
    });
    EXPECT_THROW(controller->notifyChanged(), std::runtime_error);
    EXPECT_EQ(calls, 1);

    // The guard was released: the next notification reaches the listener
    fail = false;
    controller->notifyChanged();
    EXPECT_EQ(calls, 2);
}
