/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * Tests for the dedicated Shape tool: capabilities, settings and migration of the old pen shape modes
 *
 * @license GNU GPLv2 or later
 */

#include <filesystem>  // for path, remove_all
#include <fstream>     // for ofstream
#include <optional>    // for optional
#include <string>      // for string

#include <config-test.h>
#include <glib.h>
#include <gtest/gtest.h>

#include "control/ShapeToolKind.h"
#include "control/Tool.h"
#include "control/ToolEnums.h"
#include "control/ToolHandler.h"
#include "control/settings/ButtonConfig.h"
#include "control/settings/Settings.h"
#include "model/ShapeTypes.h"
#include "util/Color.h"

namespace fs = std::filesystem;

namespace {

class StubToolListener: public ToolListener {
public:
    void toolColorChanged() override {}
    void changeColorOfSelection() override {}
    void toolSizeChanged() override {}
    void toolFillChanged() override {}
    void toolLineStyleChanged() override {}
    void eraserTypeChanged() override {}
    void toolChanged() override {}
    void toolShapeSettingsChanged() override { shapeSettingsChanges++; }
    int shapeSettingsChanges = 0;
};

auto makeTmpDir() -> fs::path {
    auto* dir = g_dir_make_tmp("xournalpp-shape-tool-XXXXXX", nullptr);
    EXPECT_NE(dir, nullptr);
    fs::path folder(dir);
    g_free(dir);
    return folder;
}

void writeFile(const fs::path& path, const std::string& content) {
    std::ofstream out(path);
    out << content;
}

}  // namespace

TEST(ShapeTool, SpecHasDrawingCaps) {
    const auto& spec = xoj::tool::getToolSpec(TOOL_SHAPE);
    EXPECT_EQ(spec.type, TOOL_SHAPE);
    EXPECT_EQ(spec.name, "shape");
    EXPECT_TRUE(spec.capabilities & TOOL_CAP_COLOR);
    EXPECT_TRUE(spec.capabilities & TOOL_CAP_SIZE);
    EXPECT_TRUE(spec.capabilities & TOOL_CAP_FILL);
    EXPECT_TRUE(spec.capabilities & TOOL_CAP_LINE_STYLE);
    EXPECT_TRUE(spec.isDrawing);
    EXPECT_TRUE(spec.singlePage);
    EXPECT_TRUE(spec.supportsTapFilter);
    EXPECT_TRUE(spec.requiresClearedSelection);
    EXPECT_EQ(toolTypeFromString("shape"), TOOL_SHAPE);
}

TEST(ShapeTool, PenLostShapeCaps) {
    for (ToolType t: {TOOL_PEN, TOOL_HIGHLIGHTER}) {
        const unsigned int caps = xoj::tool::getToolSpec(t).capabilities;
        // The pen modes that stay: default, spline, recogniser, coordinate system
        EXPECT_TRUE(caps & TOOL_CAP_SPLINE) << t;
        EXPECT_TRUE(caps & TOOL_CAP_RECOGNIZER) << t;
        EXPECT_TRUE(caps & TOOL_CAP_COORDINATE_SYSTEM) << t;
        // Nothing but the known pen capabilities (the retired shape bits 1 << 2 ... 1 << 6 stay clear)
        constexpr unsigned int penLike = TOOL_CAP_COLOR | TOOL_CAP_SIZE | TOOL_CAP_RECOGNIZER | TOOL_CAP_FILL |
                                         TOOL_CAP_SPLINE | TOOL_CAP_LINE_STYLE | TOOL_CAP_COORDINATE_SYSTEM;
        EXPECT_EQ(caps & ~penLike, 0U) << t;
    }
}

TEST(ShapeTool, KindSpecTable) {
    EXPECT_EQ(getShapeToolKindSpec(ShapeToolKind::Diamond).shape, ShapeKind::Diamond);
    EXPECT_EQ(getShapeToolKindSpec(ShapeToolKind::DoubleArrow).shape, ShapeKind::Arrow);
    EXPECT_EQ(getShapeToolKindSpec(ShapeToolKind::Line).end, ArrowHead::None);
    EXPECT_EQ(getShapeToolKindSpec(ShapeToolKind::Arrow).end, ArrowHead::Arrow);
    EXPECT_EQ(getShapeToolKindSpec(ShapeToolKind::Arrow).start, ArrowHead::None);
    EXPECT_EQ(shapeToolKindFromString("doubleArrow"), ShapeToolKind::DoubleArrow);
    EXPECT_EQ(shapeToolKindFromString("rectangle"), ShapeToolKind::Rectangle);
    EXPECT_EQ(shapeToolKindFromString("bogus"), std::nullopt);
    for (auto k: {ShapeToolKind::Rectangle, ShapeToolKind::Diamond, ShapeToolKind::Ellipse, ShapeToolKind::Line,
                  ShapeToolKind::Arrow, ShapeToolKind::DoubleArrow}) {
        const auto& spec = getShapeToolKindSpec(k);
        EXPECT_EQ(spec.kind, k);
        EXPECT_EQ(shapeToolKindFromString(spec.name), k);
    }
}

TEST(ShapeTool, KindPersists) {
    const auto folder = makeTmpDir();
    const auto path = folder / "settings.xml";
    {
        Settings settings(path);
        StubToolListener listener;
        ToolHandler tools(&listener, &settings);
        tools.selectTool(TOOL_SHAPE);
        tools.setShapeKind(ShapeToolKind::Diamond);
        tools.setShapeCorners(ShapeCorners::Sharp);
        tools.setShapeFillColor(Color(0xff00ff00U));
        tools.saveState();
        settings.save();
    }
    Settings loaded(path);
    ASSERT_TRUE(loaded.load());
    StubToolListener listener;
    ToolHandler tools(&listener, &loaded);
    tools.loadState();
    EXPECT_EQ(tools.getToolType(), TOOL_SHAPE);
    EXPECT_EQ(tools.getShapeKind(), ShapeToolKind::Diamond);
    EXPECT_EQ(tools.getShapeCorners(), ShapeCorners::Sharp);
    EXPECT_EQ(tools.getShapeFillColor(), std::optional<Color>(Color(0xff00ff00U)));
    fs::remove_all(folder);
}

TEST(ShapeTool, MigratesPenRectangleMode) {
    const auto folder = makeTmpDir();
    const auto path = folder / "settings.xml";
    writeFile(path, R"(<settings><data name="tools">)"
                    R"(<attribute name="current" type="string" value="pen"/>)"
                    R"(<data name="pen"><attribute name="drawingType" type="string" value="rectangle"/></data>)"
                    R"(<data name="highlighter"><attribute name="drawingType" type="string" value="arrow"/></data>)"
                    R"(</data></settings>)");
    Settings settings(path);
    ASSERT_TRUE(settings.load());
    StubToolListener listener;
    ToolHandler tools(&listener, &settings);
    tools.loadState();
    EXPECT_EQ(tools.getTool(TOOL_PEN).getDrawingType(), DRAWING_TYPE_DEFAULT);
    EXPECT_EQ(tools.getTool(TOOL_HIGHLIGHTER).getDrawingType(), DRAWING_TYPE_DEFAULT);
    EXPECT_EQ(tools.getShapeKind(), ShapeToolKind::Rectangle);
    fs::remove_all(folder);
}

TEST(ShapeTool, MigratesHighlighterArrowWhenPenHadNone) {
    const auto folder = makeTmpDir();
    const auto path = folder / "settings.xml";
    writeFile(path, R"(<settings><data name="tools">)"
                    R"(<attribute name="current" type="string" value="highlighter"/>)"
                    R"(<data name="pen"><attribute name="drawingType" type="string" value="spline"/></data>)"
                    R"(<data name="highlighter"><attribute name="drawingType" type="string" value="arrow"/></data>)"
                    R"(</data></settings>)");
    Settings settings(path);
    ASSERT_TRUE(settings.load());
    StubToolListener listener;
    ToolHandler tools(&listener, &settings);
    tools.loadState();
    EXPECT_EQ(tools.getTool(TOOL_PEN).getDrawingType(), DRAWING_TYPE_SPLINE);
    EXPECT_EQ(tools.getTool(TOOL_HIGHLIGHTER).getDrawingType(), DRAWING_TYPE_DEFAULT);
    EXPECT_EQ(tools.getShapeKind(), ShapeToolKind::Arrow);
    fs::remove_all(folder);
}

TEST(ShapeTool, MigratesStylusButtonShapeMode) {
    const auto folder = makeTmpDir();
    const auto path = folder / "settings.xml";
    writeFile(path, R"(<settings><data name="buttonConfig"><data name="stylus">)"
                    R"(<attribute name="tool" type="string" value="pen"/>)"
                    R"(<attribute name="drawingType" type="string" value="ellipse"/>)"
                    R"(</data></data></settings>)");
    Settings settings(path);
    ASSERT_TRUE(settings.load());
    const ButtonConfig* cfg = settings.getButtonConfig(BUTTON_STYLUS_ONE);
    EXPECT_EQ(cfg->getAction(), TOOL_SHAPE);
    EXPECT_EQ(cfg->getDrawingType(), DRAWING_TYPE_DONT_CHANGE);
    EXPECT_EQ(cfg->getShapeKind(), std::optional(ShapeToolKind::Ellipse));
    fs::remove_all(folder);
}

TEST(ShapeTool, StylusButtonKeepsMigratedKindAcrossSaveAndLoad) {
    const auto folder = makeTmpDir();
    const auto path = folder / "settings.xml";
    writeFile(path, R"(<settings><data name="buttonConfig"><data name="stylus">)"
                    R"(<attribute name="tool" type="string" value="pen"/>)"
                    R"(<attribute name="drawingType" type="string" value="line"/>)"
                    R"(</data></data></settings>)");
    {
        Settings settings(path);
        ASSERT_TRUE(settings.load());
        const ButtonConfig* cfg = settings.getButtonConfig(BUTTON_STYLUS_ONE);
        EXPECT_EQ(cfg->getAction(), TOOL_SHAPE);
        EXPECT_EQ(cfg->getShapeKind(), std::optional(ShapeToolKind::Line));
        settings.save();
    }
    Settings reloaded(path);
    ASSERT_TRUE(reloaded.load());
    const ButtonConfig* cfg = reloaded.getButtonConfig(BUTTON_STYLUS_ONE);
    EXPECT_EQ(cfg->getAction(), TOOL_SHAPE);
    EXPECT_EQ(cfg->getShapeKind(), std::optional(ShapeToolKind::Line));

    // The button draws its own kind, not the toolbar Shape tool's
    StubToolListener listener;
    ToolHandler tools(&listener, &reloaded);
    tools.setShapeKind(ShapeToolKind::Rectangle);
    cfg->initButton(&tools, BUTTON_STYLUS_ONE);
    cfg->applyNoChangeSettings(&tools, BUTTON_STYLUS_ONE);
    ASSERT_TRUE(tools.pointActiveToolToButtonTool(BUTTON_STYLUS_ONE));
    EXPECT_EQ(tools.getShapeKind(), ShapeToolKind::Line);
    fs::remove_all(folder);
}

TEST(ShapeTool, ButtonWithoutKindUsesToolbarShapeKind) {
    Settings settings{fs::path{}};
    StubToolListener listener;
    ToolHandler tools(&listener, &settings);
    tools.setShapeKind(ShapeToolKind::Diamond);
    ButtonConfig cfg(TOOL_SHAPE, std::nullopt, TOOL_SIZE_NONE, DRAWING_TYPE_DONT_CHANGE, ERASER_TYPE_NONE);
    EXPECT_FALSE(cfg.getShapeKind().has_value());
    cfg.initButton(&tools, BUTTON_STYLUS_ONE);
    cfg.applyNoChangeSettings(&tools, BUTTON_STYLUS_ONE);
    ASSERT_TRUE(tools.pointActiveToolToButtonTool(BUTTON_STYLUS_ONE));
    EXPECT_EQ(tools.getShapeKind(), ShapeToolKind::Diamond);
}

TEST(ShapeTool, CurrentStyleForDoubleArrow) {
    Settings settings{fs::path{}};
    StubToolListener listener;
    ToolHandler tools(&listener, &settings);
    tools.setShapeKind(ShapeToolKind::DoubleArrow);
    ShapeStyle style = tools.currentShapeStyle();
    EXPECT_EQ(style.startHead, ArrowHead::Arrow);
    EXPECT_EQ(style.endHead, ArrowHead::Arrow);

    tools.setShapeKind(ShapeToolKind::Rectangle);
    style = tools.currentShapeStyle();
    EXPECT_EQ(style.startHead, ArrowHead::None);
    EXPECT_EQ(style.endHead, ArrowHead::None);
}

TEST(ShapeTool, CurrentStyleUsesShapeToolSettings) {
    Settings settings{fs::path{}};
    StubToolListener listener;
    ToolHandler tools(&listener, &settings);
    tools.selectTool(TOOL_SHAPE);
    tools.setSize(TOOL_SIZE_THICK);
    tools.setColor(Color(0xffff0000U), false);
    tools.setShapeCorners(ShapeCorners::Sharp);

    ShapeStyle style = tools.currentShapeStyle();
    EXPECT_DOUBLE_EQ(style.width, tools.getToolThickness(TOOL_SHAPE)[TOOL_SIZE_THICK]);
    EXPECT_EQ(style.corners, ShapeCorners::Sharp);
    EXPECT_FALSE(style.fill.has_value());

    // Fill without its own colour: tool colour at the fill opacity
    tools.setFillEnabled(true);
    tools.getTool(TOOL_SHAPE).setFillAlpha(100);
    style = tools.currentShapeStyle();
    ASSERT_TRUE(style.fill.has_value());
    EXPECT_EQ(style.fill->red, 0xff);
    EXPECT_EQ(style.fill->green, 0x00);
    EXPECT_EQ(style.fill->alpha, 100);

    // Own fill colour wins, still at the fill opacity
    tools.setShapeFillColor(Color(0xff0000ffU));
    style = tools.currentShapeStyle();
    ASSERT_TRUE(style.fill.has_value());
    EXPECT_EQ(style.fill->blue, 0xff);
    EXPECT_EQ(style.fill->red, 0x00);
    EXPECT_EQ(style.fill->alpha, 100);

    // Another active tool does not change the Shape tool's style
    tools.selectTool(TOOL_PEN);
    EXPECT_EQ(tools.currentShapeStyle(), style);
}

TEST(ShapeTool, ColourIsIndependentOfPen) {
    Settings settings{fs::path{}};
    StubToolListener listener;
    ToolHandler tools(&listener, &settings);
    const Color penBefore = tools.getTool(TOOL_PEN).getColor();
    tools.selectTool(TOOL_SHAPE);
    tools.setColor(Color(0xff123456U), true);
    EXPECT_EQ(tools.getTool(TOOL_PEN).getColor(), penBefore);
    EXPECT_EQ(tools.getTool(TOOL_SHAPE).getColor(), Color(0xff123456U));
}

TEST(ShapeTool, HeadStyleAppliesToTheKindsHeads) {
    Settings settings{fs::path{}};
    StubToolListener listener;
    ToolHandler tools(&listener, &settings);
    tools.selectTool(TOOL_SHAPE);

    tools.setShapeKind(ShapeToolKind::Arrow);
    tools.setShapeHeadStyle(ArrowHead::Triangle);
    EXPECT_EQ(tools.getShapeHeadStyle(), ArrowHead::Triangle);
    ShapeStyle style = tools.currentShapeStyle();
    EXPECT_EQ(style.startHead, ArrowHead::None);
    EXPECT_EQ(style.endHead, ArrowHead::Triangle);

    tools.setShapeKind(ShapeToolKind::DoubleArrow);
    tools.setShapeHeadStyle(ArrowHead::Dot);
    style = tools.currentShapeStyle();
    EXPECT_EQ(style.startHead, ArrowHead::Dot);
    EXPECT_EQ(style.endHead, ArrowHead::Dot);

    tools.setShapeKind(ShapeToolKind::Line);
    tools.setShapeHeadStyle(ArrowHead::Bar);
    style = tools.currentShapeStyle();
    EXPECT_EQ(style.startHead, ArrowHead::None);
    EXPECT_EQ(style.endHead, ArrowHead::None);
}

TEST(ShapeTool, OpacityGoesIntoTheStyle) {
    Settings settings{fs::path{}};
    StubToolListener listener;
    ToolHandler tools(&listener, &settings);
    tools.selectTool(TOOL_SHAPE);
    EXPECT_EQ(tools.currentShapeStyle().opacity, 1.0);

    tools.setShapeOpacity(0.3);
    EXPECT_EQ(tools.getShapeOpacity(), 0.3);
    EXPECT_EQ(tools.currentShapeStyle().opacity, 0.3);

    tools.setShapeOpacity(4);
    EXPECT_EQ(tools.currentShapeStyle().opacity, 1.0);
    tools.setShapeOpacity(-2);
    EXPECT_EQ(tools.currentShapeStyle().opacity, 0.0);
}

TEST(ShapeTool, HeadStyleAndOpacityPersist) {
    const auto folder = makeTmpDir();
    const auto path = folder / "settings.xml";
    {
        Settings settings(path);
        StubToolListener listener;
        ToolHandler tools(&listener, &settings);
        tools.selectTool(TOOL_SHAPE);
        EXPECT_EQ(tools.getShapePathMode(), PathMode::Curved);
        tools.setShapeHeadStyle(ArrowHead::Bar);
        tools.setShapePathMode(PathMode::Sharp);
        tools.setShapeOpacity(0.4);
        tools.saveState();
        settings.save();
    }
    Settings loaded(path);
    ASSERT_TRUE(loaded.load());
    StubToolListener listener;
    ToolHandler tools(&listener, &loaded);
    tools.loadState();
    EXPECT_EQ(tools.getShapeHeadStyle(), ArrowHead::Bar);
    EXPECT_EQ(tools.getShapePathMode(), PathMode::Sharp);
    EXPECT_EQ(tools.getToolbarShapePathMode(), PathMode::Sharp);
    EXPECT_EQ(tools.currentShapeStyle().pathMode, PathMode::Sharp);
    EXPECT_EQ(tools.toolbarShapeStyle().pathMode, PathMode::Sharp);
    EXPECT_EQ(tools.getShapeOpacity(), 0.4);
    EXPECT_EQ(listener.shapeSettingsChanges, 0);  // loading fires no event
    fs::remove_all(folder);
}

TEST(ShapeTool, InvalidPathModeFallsBackToCurved) {
    const auto folder = makeTmpDir();
    const auto path = folder / "settings.xml";
    writeFile(path, R"(<settings><data name="tools">)"
                    R"(<attribute name="current" type="string" value="shape"/>)"
                    R"(<data name="shape"><attribute name="shapePathMode" type="string" value="bogus"/></data>)"
                    R"(</data></settings>)");
    Settings settings(path);
    ASSERT_TRUE(settings.load());
    StubToolListener listener;
    ToolHandler tools(&listener, &settings);
    tools.loadState();
    EXPECT_EQ(tools.getShapePathMode(), PathMode::Curved);
    fs::remove_all(folder);
}

TEST(ShapeTool, ShapeSettingChangesNotifyListener) {
    Settings settings{fs::path{}};
    StubToolListener listener;
    ToolHandler tools(&listener, &settings);
    tools.selectTool(TOOL_SHAPE);
    listener.shapeSettingsChanges = 0;

    tools.setShapeKind(ShapeToolKind::Diamond);
    EXPECT_EQ(listener.shapeSettingsChanges, 1);
    tools.setShapeKind(ShapeToolKind::Diamond);
    EXPECT_EQ(listener.shapeSettingsChanges, 1);

    tools.setShapeCorners(ShapeCorners::Sharp);
    EXPECT_EQ(listener.shapeSettingsChanges, 2);
    tools.setShapeCorners(ShapeCorners::Sharp);
    EXPECT_EQ(listener.shapeSettingsChanges, 2);

    tools.setShapeFillColor(Color(0xff00ff00U));
    EXPECT_EQ(listener.shapeSettingsChanges, 3);
    tools.setShapeFillColor(Color(0xff00ff00U));
    EXPECT_EQ(listener.shapeSettingsChanges, 3);
    tools.setShapeFillColor(std::nullopt);
    EXPECT_EQ(listener.shapeSettingsChanges, 4);

    tools.setShapeHeadStyle(ArrowHead::Dot);
    EXPECT_EQ(listener.shapeSettingsChanges, 5);
    tools.setShapeHeadStyle(ArrowHead::Dot);
    EXPECT_EQ(listener.shapeSettingsChanges, 5);

    tools.setShapeOpacity(0.5);
    EXPECT_EQ(listener.shapeSettingsChanges, 6);
    tools.setShapeOpacity(0.5);
    EXPECT_EQ(listener.shapeSettingsChanges, 6);
    tools.setShapeOpacity(9);  // clamps to 1: a change
    EXPECT_EQ(listener.shapeSettingsChanges, 7);
    tools.setShapeOpacity(1);  // already 1
    EXPECT_EQ(listener.shapeSettingsChanges, 7);
}

TEST(ShapeTool, PenUnaffectedByShapeSettings) {
    Settings settings{fs::path{}};
    StubToolListener listener;
    ToolHandler tools(&listener, &settings);
    const Tool& pen = tools.getTool(TOOL_PEN);
    const Color color = pen.getColor();
    const ToolSize size = pen.getSize();
    const int fill = pen.getFill();
    const int fillAlpha = pen.getFillAlpha();
    const LineStyle lineStyle = pen.getLineStyle();

    tools.selectTool(TOOL_SHAPE);
    tools.setShapeKind(ShapeToolKind::Arrow);
    tools.setShapeCorners(ShapeCorners::Sharp);
    tools.setShapeFillColor(Color(0xff00ff00U));
    tools.setShapeHeadStyle(ArrowHead::Triangle);
    tools.setShapeOpacity(0.2);

    EXPECT_EQ(pen.getColor(), color);
    EXPECT_EQ(pen.getSize(), size);
    EXPECT_EQ(pen.getFill(), fill);
    EXPECT_EQ(pen.getFillAlpha(), fillAlpha);
    EXPECT_EQ(pen.getLineStyle(), lineStyle);
}
