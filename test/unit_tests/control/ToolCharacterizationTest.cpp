/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * What every tool does, as one table per question. These tables pin the behaviour of the tools while the answers move
 * from checks on ToolType to the tool objects: they must not change with that move.
 *
 * @license GNU GPLv2 or later
 */

#include <array>     // for array
#include <fstream>   // for ifstream
#include <iterator>  // for istreambuf_iterator
#include <map>       // for map
#include <memory>    // for unique_ptr, make_unique
#include <optional>  // for optional
#include <set>       // for set
#include <string>    // for string
#include <utility>   // for pair

#include <config-test.h>
#include <glib.h>
#include <gtest/gtest.h>

#include "control/Control.h"
#include "control/Tool.h"
#include "control/ToolEnums.h"
#include "control/ToolHandler.h"
#include "control/canvastool/BuiltinTools.h"
#include "control/canvastool/CanvasTool.h"
#include "control/settings/ButtonConfig.h"
#include "control/settings/Settings.h"
#include "control/stylebar/StyleBarModel.h"
#include "control/stylebar/ToolStyleProvider.h"
#include "gui/GladeSearchpath.h"
#include "gui/WindowToolUi.h"
#include "gui/inputdevices/BareKeyShortcuts.h"
#include "util/Color.h"

#include "filesystem.h"

namespace {

class StubListener: public ToolListener {
public:
    void toolColorChanged() override {}
    void changeColorOfSelection() override {}
    void toolSizeChanged() override {}
    void toolFillChanged() override {}
    void toolLineStyleChanged() override {}
    void eraserTypeChanged() override {}
    void toolChanged() override {}
    void toolShapeSettingsChanged() override {}
};

/// The tool types a user can select: every value of the enum but NONE
constexpr int FIRST_TOOL = TOOL_PEN;
constexpr int LAST_TOOL = TOOL_END_ENTRY - 1;

/**
 * One row per tool type, in the order of the enum:
 *  - name: as written to the settings
 *  - caps: C colour, S size, F fill, L line style, A alignment, J justify, R recognizer, P spline, X coordinate system
 *  - flags: s selects, 1 selects one layer, m Smart Select, p selects PDF text, c clears the selection when chosen,
 *           d draws, g stays on one page, o takes events off the page, t short taps can be filtered
 */
struct Row {
    ToolType type;
    const char* name;
    const char* caps;
    const char* flags;
};

constexpr std::array<Row, TOOL_COUNT> ROWS{{
        {TOOL_PEN, "pen", "CSFLRPX", "cdt"},
        {TOOL_ERASER, "eraser", "S", "cd"},
        {TOOL_HIGHLIGHTER, "highlighter", "CSFRPX", "cdt"},
        {TOOL_TEXT, "text", "CAJ", "c"},
        {TOOL_IMAGE, "image", "", "c"},
        {TOOL_SELECT_RECT, "selectRect", "", "s1g"},
        {TOOL_SELECT_REGION, "selectRegion", "", "s1g"},
        {TOOL_SELECT_MULTILAYER_RECT, "selectMultiLayerRect", "", "sg"},
        {TOOL_SELECT_MULTILAYER_REGION, "selectMultiLayerRegion", "", "sg"},
        {TOOL_SELECT_OBJECT, "selectObject", "", "s1g"},
        {TOOL_PLAY_OBJECT, "playObject", "", ""},
        {TOOL_VERTICAL_SPACE, "verticalSpace", "", "c"},
        {TOOL_HAND, "hand", "", "t"},
        {TOOL_DRAW_RECT, "drawRect", "", "gt"},
        {TOOL_DRAW_ELLIPSE, "drawEllipse", "", "gt"},
        {TOOL_DRAW_ARROW, "drawArrow", "", "gt"},
        {TOOL_DRAW_DOUBLE_ARROW, "drawDoubleArrow", "", "gt"},
        {TOOL_DRAW_COORDINATE_SYSTEM, "drawCoordinateSystem", "", "gt"},
        {TOOL_DRAW_SPLINE, "drawSpline", "", "got"},
        {TOOL_SELECT_PDF_TEXT_LINEAR, "selectPdfTextLinear", "C", "pg"},
        {TOOL_SELECT_PDF_TEXT_RECT, "selectPdfTextRect", "C", "pcg"},
        {TOOL_LASER_POINTER_PEN, "laserPointerPen", "CS", "t"},
        {TOOL_LASER_POINTER_HIGHLIGHTER, "laserPointerHighlighter", "CS", "t"},
        {TOOL_LINK, "link", "", "g"},
        {TOOL_LATEX, "latex", "C", "c"},
        {TOOL_SMART_SELECT, "smartSelect", "C", "s1g"},
        {TOOL_SHAPE, "shape", "CSFL", "cdgt"},
}};

std::string capsOf(const ToolHandler& h) {
    std::string out;
    static constexpr std::pair<ToolCapabilities, char> CAPS[] = {
            {TOOL_CAP_COLOR, 'C'},      {TOOL_CAP_SIZE, 'S'},   {TOOL_CAP_FILL, 'F'},
            {TOOL_CAP_LINE_STYLE, 'L'}, {TOOL_CAP_ALIGN, 'A'},  {TOOL_CAP_JUSTIFY, 'J'},
            {TOOL_CAP_RECOGNIZER, 'R'}, {TOOL_CAP_SPLINE, 'P'}, {TOOL_CAP_COORDINATE_SYSTEM, 'X'}};
    for (const auto& [cap, letter]: CAPS) {
        if (h.hasCapability(cap)) {
            out += letter;
        }
    }
    return out;
}

std::string flagsOf(const ToolHandler& h) {
    const ToolType t = h.getToolType();
    std::string out;
    auto add = [&out](bool value, char letter) {
        if (value) {
            out += letter;
        }
    };
    add(isSelectToolType(t), 's');
    add(isSelectToolTypeSingleLayer(t), '1');
    add(xoj::tool::isPdfSelectionTool(t), 'p');
    add(requiresClearedSelection(t), 'c');
    add(h.isDrawingTool(), 'd');
    add(h.isSinglePageTool(), 'g');
    add(h.acceptsOutOfPageEvents(), 'o');
    add(h.supportsTapFilter(), 't');
    return out;
}

TEST(ToolCharacterization, theTableListsEveryTool) {
    for (int i = FIRST_TOOL; i <= LAST_TOOL; ++i) {
        EXPECT_EQ(ROWS[i - FIRST_TOOL].type, static_cast<ToolType>(i)) << i;
    }
}

TEST(ToolCharacterization, namesAndCapabilitiesAndFlags) {
    Settings settings{fs::path{}};
    StubListener listener;
    ToolHandler tools(&listener, &settings);
    for (const Row& row: ROWS) {
        SCOPED_TRACE(row.name);
        tools.selectTool(row.type);
        EXPECT_EQ(tools.getToolType(), row.type);
        EXPECT_EQ(tools.getActiveTool()->getName(), row.name);
        EXPECT_EQ(toolTypeFromString(row.name), row.type);
        EXPECT_EQ(capsOf(tools), row.caps);
        EXPECT_EQ(flagsOf(tools), row.flags);
    }
}

TEST(ToolCharacterization, penAndHighlighterModesChangeThePageFlags) {
    struct Mode {
        DrawingType mode;
        const char* flags;
    };
    static constexpr Mode MODES[] = {{DRAWING_TYPE_DEFAULT, "cdt"},
                                     {DRAWING_TYPE_SHAPE_RECOGNIZER, "cdt"},
                                     {DRAWING_TYPE_COORDINATE_SYSTEM, "cdgt"},
                                     {DRAWING_TYPE_SPLINE, "cdgot"}};
    Settings settings{fs::path{}};
    StubListener listener;
    ToolHandler tools(&listener, &settings);
    for (ToolType type: {TOOL_PEN, TOOL_HIGHLIGHTER}) {
        for (const Mode& m: MODES) {
            SCOPED_TRACE(std::string(toolTypeToString(type)) + " " + std::string(drawingTypeToString(m.mode)));
            tools.selectTool(type);
            tools.setDrawingType(m.mode);
            EXPECT_EQ(flagsOf(tools), m.flags);
        }
    }
}

/// Which capability a tool is missing altogether: thickness presets
TEST(ToolCharacterization, thicknessPresets) {
    const std::map<ToolType, std::array<double, 5>> expected{
            {TOOL_PEN, {0.42, 0.85, 1.41, 2.26, 5.67}},
            {TOOL_ERASER, {1.0, 2.83, 8.50, 12.0, 18.0}},
            {TOOL_HIGHLIGHTER, {1.0, 2.83, 8.50, 19.84, 30.0}},
            {TOOL_LASER_POINTER_PEN, {0.7, 1.41, 2.4, 4.0, 7.0}},
            {TOOL_LASER_POINTER_HIGHLIGHTER, {1.0, 2.83, 8.50, 19.84, 30.0}},
            {TOOL_SHAPE, {0.42, 0.85, 1.41, 2.26, 5.67}}};
    Settings settings{fs::path{}};
    StubListener listener;
    ToolHandler tools(&listener, &settings);
    for (const Row& row: ROWS) {
        SCOPED_TRACE(row.name);
        const double* thickness = tools.getToolThickness(row.type);
        const auto it = expected.find(row.type);
        ASSERT_EQ(thickness != nullptr, it != expected.end());
        if (thickness) {
            for (size_t i = 0; i < 5; ++i) {
                EXPECT_DOUBLE_EQ(thickness[i], it->second[i]) << i;
            }
        }
    }
}

/// The attributes a tool writes to the settings, in alphabetical order
std::string savedAttributes(Settings& settings, const std::string& tool) {
    std::string out;
    for (auto& [name, attribute]: settings.getCustomElement("tools").child(tool).attributes()) {
        out += (out.empty() ? "" : " ") + name;
    }
    return out;
}

TEST(ToolCharacterization, whatEveryToolSaves) {
    const std::map<ToolType, const char*> expected{
            {TOOL_PEN, "color drawingType fill fillAlpha size style"},
            {TOOL_ERASER, "size type"},
            {TOOL_HIGHLIGHTER, "color drawingType fill fillAlpha size"},
            {TOOL_TEXT, "align color justify textHighlightColor"},
            {TOOL_SELECT_PDF_TEXT_LINEAR, "color"},
            {TOOL_SELECT_PDF_TEXT_RECT, "color"},
            {TOOL_LASER_POINTER_PEN, "color size"},
            {TOOL_LASER_POINTER_HIGHLIGHTER, "color size"},
            {TOOL_LATEX, "color"},
            {TOOL_SMART_SELECT, "color"},
            {TOOL_SHAPE,
             "color fill fillAlpha shapeCorners shapeHeadStyle shapeKind shapeOpacity shapePathMode size style"}};
    Settings settings{fs::path{}};
    StubListener listener;
    ToolHandler tools(&listener, &settings);
    tools.saveState();
    for (const Row& row: ROWS) {
        SCOPED_TRACE(row.name);
        const auto it = expected.find(row.type);
        EXPECT_EQ(savedAttributes(settings, row.name), it == expected.end() ? "" : it->second);
    }
}

TEST(ToolCharacterization, theSavedToolIsSelectedAgain) {
    for (const Row& row: ROWS) {
        SCOPED_TRACE(row.name);
        Settings settings{fs::path{}};
        StubListener listener;
        {
            ToolHandler tools(&listener, &settings);
            tools.selectTool(row.type);
            tools.saveState();
        }
        std::string current;
        ASSERT_TRUE(settings.getCustomElement("tools").getString("current", current));
        EXPECT_EQ(current, row.name);
        ToolHandler loaded(&listener, &settings);
        loaded.loadState();
        EXPECT_EQ(loaded.getToolType(), row.type);
        EXPECT_EQ(loaded.getToolbarToolType(), row.type);
    }
}

/// The settings are saved when the window closes, which a held button does not prevent
TEST(ToolCharacterization, theToolOfAHeldButtonIsNotSavedAsTheChosenOne) {
    Settings settings{fs::path{}};
    StubListener listener;
    ToolHandler tools(&listener, &settings);
    tools.selectTool(TOOL_ERASER);
    tools.setEraserType(ERASER_TYPE_WHITEOUT);
    *settings.getButtonConfig(BUTTON_STYLUS_ONE) = ButtonConfig(TOOL_ERASER, std::nullopt, TOOL_SIZE_NONE,
                                                                DRAWING_TYPE_DONT_CHANGE, ERASER_TYPE_DELETE_STROKE);
    tools.loadButtonSettings();
    tools.selectTool(TOOL_PEN);
    ASSERT_TRUE(tools.pointActiveToolToButtonTool(BUTTON_STYLUS_ONE));
    tools.saveState();

    std::string current, eraser;
    ASSERT_TRUE(settings.getCustomElement("tools").getString("current", current));
    EXPECT_EQ(current, "pen");
    ASSERT_TRUE(settings.getCustomElement("tools").child("eraser").getString("type", eraser));
    EXPECT_EQ(eraser, "whiteout") << "the toolbar's eraser, not the one of the button";
}

fs::path makeTmpSettingsFile() {
    auto* dir = g_dir_make_tmp("xournalpp-tool-char-XXXXXX", nullptr);
    EXPECT_NE(dir, nullptr);
    fs::path path = fs::path(dir) / "settings.xml";
    g_free(dir);
    return path;
}

/// The toolbar and button configuration: every tool can be the action of a button, and survives save and load
TEST(ToolCharacterization, buttonConfigRoundTripsForEveryTool) {
    const auto path = makeTmpSettingsFile();
    for (const Row& row: ROWS) {
        SCOPED_TRACE(row.name);
        {
            Settings settings(path);
            ButtonConfig* cfg = settings.getButtonConfig(BUTTON_STYLUS_ONE);
            *cfg = ButtonConfig(row.type, Color(0xff123456U), TOOL_SIZE_THICK, DRAWING_TYPE_DEFAULT,
                                ERASER_TYPE_WHITEOUT, STROKE_TYPE_DASHED);
            settings.save();
        }
        Settings loaded(path);
        ASSERT_TRUE(loaded.load());
        const ButtonConfig* cfg = loaded.getButtonConfig(BUTTON_STYLUS_ONE);
        EXPECT_EQ(cfg->getAction(), row.type);

        StubListener listener;
        ToolHandler tools(&listener, &loaded);
        cfg->initButton(&tools, BUTTON_STYLUS_ONE);
        ASSERT_TRUE(tools.pointActiveToolToButtonTool(BUTTON_STYLUS_ONE));
        EXPECT_EQ(tools.getToolType(), row.type);
        const std::string caps = row.caps;
        EXPECT_EQ(tools.getSize() == TOOL_SIZE_THICK, caps.find('S') != std::string::npos);
        EXPECT_EQ(tools.getColor() == Color(0xff123456U), caps.find('C') != std::string::npos);
        // Only the pen's line style is part of a button's settings
        EXPECT_EQ(tools.getLineStyle().hasDashes(), row.type == TOOL_PEN);
        EXPECT_EQ(tools.getActiveTool()->getEraserType() == ERASER_TYPE_WHITEOUT, row.type == TOOL_ERASER);

        // The default tool of the toolbar, set the same way
        ToolHandler toolbar(&listener, &loaded);
        cfg->applyConfigToToolbarTool(&toolbar);
        EXPECT_EQ(toolbar.getToolbarToolType(), row.type);
        EXPECT_EQ(toolbar.getSize() == TOOL_SIZE_THICK, caps.find('S') != std::string::npos);
        EXPECT_EQ(toolbar.getColor() == Color(0xff123456U), caps.find('C') != std::string::npos);
    }
    fs::remove_all(path.parent_path());
}

/// A button that does not say how its tool looks takes it from the toolbar's tool
TEST(ToolCharacterization, buttonWithoutSettingsCopiesTheToolbarTool) {
    for (const Row& row: ROWS) {
        SCOPED_TRACE(row.name);
        Settings settings{fs::path{}};
        StubListener listener;
        ToolHandler tools(&listener, &settings);
        const std::string caps = row.caps;
        Tool& toolbarTool = tools.getTool(row.type);
        if (caps.find('S') != std::string::npos) {
            toolbarTool.setSize(TOOL_SIZE_VERY_THICK);
        }
        if (caps.find('C') != std::string::npos) {
            toolbarTool.setColor(Color(0xff654321U));
        }
        ButtonConfig cfg(row.type, std::nullopt, TOOL_SIZE_NONE, DRAWING_TYPE_DONT_CHANGE, ERASER_TYPE_NONE);
        cfg.initButton(&tools, BUTTON_STYLUS_ONE);
        EXPECT_TRUE(cfg.applyNoChangeSettings(&tools, BUTTON_STYLUS_ONE));
        ASSERT_TRUE(tools.pointActiveToolToButtonTool(BUTTON_STYLUS_ONE));
        if (caps.find('S') != std::string::npos) {
            EXPECT_EQ(tools.getSize(), TOOL_SIZE_VERY_THICK);
        }
        if (caps.find('C') != std::string::npos) {
            EXPECT_EQ(tools.getColor(), Color(0xff654321U));
        }
    }
}

/// The <data name="..."> block of a settings file, as it is in the file
std::string blockOf(const fs::path& file, const std::string& name) {
    std::ifstream in(file, std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    const auto begin = text.find("  <data name=\"" + name + "\">");
    const auto end = text.find("\n  </data>\n", begin);
    return begin == std::string::npos || end == std::string::npos ? "" :
                                                                    text.substr(begin, end - begin) + "\n  </data>\n";
}

/// Every built-in tool with a value of its own in every setting it has
void setEverySetting(ToolHandler& tools) {
    int n = 0;
    for (const Row& row: ROWS) {
        Tool& tool = tools.getTool(row.type);
        const std::string caps = row.caps;
        ++n;
        if (caps.find('C') != std::string::npos) {
            tool.setColor(Color(0x80000000U + static_cast<uint32_t>(n) * 0x010203U));
        }
        if (caps.find('S') != std::string::npos) {
            tool.setSize(static_cast<ToolSize>(n % 5));
        }
        if (caps.find('F') != std::string::npos) {
            tool.setFill(true);
            tool.setFillAlpha(n);
        }
        if (caps.find('P') != std::string::npos) {
            tool.setDrawingType(row.type == TOOL_PEN ? DRAWING_TYPE_SPLINE : DRAWING_TYPE_SHAPE_RECOGNIZER);
        }
        if (caps.find('L') != std::string::npos) {
            tool.setLineStyle(strokeTypeToLineStyle(STROKE_TYPE_DOTTED));
        }
        if (caps.find('A') != std::string::npos) {
            tool.setTextAlignment(TextAlignment::RIGHT);
        }
        if (caps.find('J') != std::string::npos) {
            tool.setTextJustify(true);
        }
    }
    tools.getTool(TOOL_ERASER).setEraserType(ERASER_TYPE_WHITEOUT);
    tools.setTextHighlightColor(Color(0x40ff0000U));
    tools.selectTool(TOOL_SHAPE);
    tools.setShapeKind(ShapeToolKind::Ellipse);
    tools.setShapeCorners(ShapeCorners::Sharp);
    tools.setShapeFillColor(Color(0x0000ff00U));
    tools.setShapeHeadStyle(ArrowHead::Triangle);
    tools.setShapePathMode(PathMode::Sharp);
    tools.setShapeOpacity(0.5);
}

/// The exact text of the settings of the tools: files of this form exist and have to be read for ever
constexpr const char* SAVED_TOOLS = R"xml(  <data name="tools">
    <attribute name="current" type="string" value="shape"/>
    <data name="drawArrow"/>
    <data name="drawCoordinateSystem"/>
    <data name="drawDoubleArrow"/>
    <data name="drawEllipse"/>
    <data name="drawRect"/>
    <data name="drawSpline"/>
    <data name="eraser">
      <attribute name="size" type="string" value="MEDIUM"/>
      <attribute name="type" type="string" value="whiteout"/>
    </data>
    <data name="hand"/>
    <data name="highlighter">
      <attribute name="color" type="hex" value="80030609"/>
      <attribute name="drawingType" type="string" value="strokeRecognizer"/>
      <attribute name="fill" type="int" value="1"/>
      <attribute name="fillAlpha" type="int" value="3"/>
      <attribute name="size" type="string" value="BIG"/>
    </data>
    <data name="image"/>
    <data name="laserPointerHighlighter">
      <attribute name="color" type="hex" value="80172e45"/>
      <attribute name="size" type="string" value="BIG"/>
    </data>
    <data name="laserPointerPen">
      <attribute name="color" type="hex" value="80162c42"/>
      <attribute name="size" type="string" value="MEDIUM"/>
    </data>
    <data name="latex">
      <attribute name="color" type="hex" value="8019324b"/>
    </data>
    <data name="link"/>
    <data name="pen">
      <attribute name="color" type="hex" value="80010203"/>
      <attribute name="drawingType" type="string" value="spline"/>
      <attribute name="fill" type="int" value="1"/>
      <attribute name="fillAlpha" type="int" value="1"/>
      <attribute name="size" type="string" value="THIN"/>
      <attribute name="style" type="string" value="dot"/>
    </data>
    <data name="playObject"/>
    <data name="selectMultiLayerRect"/>
    <data name="selectMultiLayerRegion"/>
    <data name="selectObject"/>
    <data name="selectPdfTextLinear">
      <attribute name="color" type="hex" value="8014283c"/>
    </data>
    <data name="selectPdfTextRect">
      <attribute name="color" type="hex" value="80152a3f"/>
    </data>
    <data name="selectRect"/>
    <data name="selectRegion"/>
    <data name="shape">
      <attribute name="color" type="hex" value="801b3651"/>
      <attribute name="fill" type="int" value="1"/>
      <attribute name="fillAlpha" type="int" value="27"/>
      <attribute name="shapeCorners" type="string" value="sharp"/>
      <attribute name="shapeFillColor" type="hex" value="00ff00"/>
      <attribute name="shapeHeadStyle" type="string" value="triangle"/>
      <attribute name="shapeKind" type="string" value="ellipse"/>
      <attribute name="shapeOpacity" type="double" value="0.5"/>
      <attribute name="shapePathMode" type="string" value="sharp"/>
      <attribute name="size" type="string" value="MEDIUM"/>
      <attribute name="style" type="string" value="dot"/>
    </data>
    <data name="smartSelect">
      <attribute name="color" type="hex" value="801a344e"/>
    </data>
    <data name="text">
      <attribute name="align" type="int" value="2"/>
      <attribute name="color" type="hex" value="8004080c"/>
      <attribute name="justify" type="boolean" value="true"/>
      <attribute name="textHighlightColor" type="hex" value="40ff0000"/>
    </data>
    <data name="verticalSpace"/>
  </data>
)xml";

TEST(ToolCharacterization, theTextOfTheSavedToolSettings) {
    const auto path = makeTmpSettingsFile();
    {
        Settings settings(path);
        StubListener listener;
        ToolHandler tools(&listener, &settings);
        setEverySetting(tools);
        tools.saveState();
        settings.save();
    }
    EXPECT_EQ(blockOf(path, "tools"), SAVED_TOOLS);

    // What was written is read, and written the same way again
    Settings settings(path);
    ASSERT_TRUE(settings.load());
    StubListener listener;
    ToolHandler tools(&listener, &settings);
    tools.loadState();
    EXPECT_EQ(tools.getToolType(), TOOL_SHAPE);
    tools.saveState();
    settings.save();
    EXPECT_EQ(blockOf(path, "tools"), SAVED_TOOLS);
    fs::remove_all(path.parent_path());
}

/// The exact text of the settings of the buttons, one tool after the other on the same button
constexpr const char* SAVED_BUTTONS = R"xml(    <data name="stylus">
      <attribute name="color" type="hex" value="ff123456"/>
      <attribute name="drawingType" type="string" value="default"/>
      <attribute name="size" type="string" value="thick"/>
      <attribute name="strokeType" type="string" value="dashed"/>
      <attribute name="tool" type="string" value="pen"/>
    <data name="stylus">
      <attribute name="eraserMode" type="string" value="whiteout"/>
      <attribute name="size" type="string" value="thick"/>
      <attribute name="tool" type="string" value="eraser"/>
    <data name="stylus">
      <attribute name="color" type="hex" value="ff123456"/>
      <attribute name="drawingType" type="string" value="default"/>
      <attribute name="size" type="string" value="thick"/>
      <attribute name="tool" type="string" value="highlighter"/>
    <data name="stylus">
      <attribute name="color" type="hex" value="ff123456"/>
      <attribute name="tool" type="string" value="text"/>
    <data name="stylus">
      <attribute name="tool" type="string" value="image"/>
    <data name="stylus">
      <attribute name="tool" type="string" value="selectRect"/>
    <data name="stylus">
      <attribute name="tool" type="string" value="selectRegion"/>
    <data name="stylus">
      <attribute name="tool" type="string" value="selectMultiLayerRect"/>
    <data name="stylus">
      <attribute name="tool" type="string" value="selectMultiLayerRegion"/>
    <data name="stylus">
      <attribute name="tool" type="string" value="selectObject"/>
    <data name="stylus">
      <attribute name="tool" type="string" value="playObject"/>
    <data name="stylus">
      <attribute name="tool" type="string" value="verticalSpace"/>
    <data name="stylus">
      <attribute name="tool" type="string" value="hand"/>
    <data name="stylus">
      <attribute name="tool" type="string" value="drawRect"/>
    <data name="stylus">
      <attribute name="tool" type="string" value="drawEllipse"/>
    <data name="stylus">
      <attribute name="tool" type="string" value="drawArrow"/>
    <data name="stylus">
      <attribute name="tool" type="string" value="drawDoubleArrow"/>
    <data name="stylus">
      <attribute name="tool" type="string" value="drawCoordinateSystem"/>
    <data name="stylus">
      <attribute name="tool" type="string" value="drawSpline"/>
    <data name="stylus">
      <attribute name="color" type="hex" value="ff123456"/>
      <attribute name="tool" type="string" value="selectPdfTextLinear"/>
    <data name="stylus">
      <attribute name="color" type="hex" value="ff123456"/>
      <attribute name="tool" type="string" value="selectPdfTextRect"/>
    <data name="stylus">
      <attribute name="color" type="hex" value="ff123456"/>
      <attribute name="size" type="string" value="thick"/>
      <attribute name="tool" type="string" value="laserPointerPen"/>
    <data name="stylus">
      <attribute name="color" type="hex" value="ff123456"/>
      <attribute name="size" type="string" value="thick"/>
      <attribute name="tool" type="string" value="laserPointerHighlighter"/>
    <data name="stylus">
      <attribute name="tool" type="string" value="link"/>
    <data name="stylus">
      <attribute name="color" type="hex" value="ff123456"/>
      <attribute name="tool" type="string" value="latex"/>
    <data name="stylus">
      <attribute name="color" type="hex" value="ff123456"/>
      <attribute name="tool" type="string" value="smartSelect"/>
    <data name="stylus">
      <attribute name="color" type="hex" value="ff123456"/>
      <attribute name="size" type="string" value="thick"/>
      <attribute name="tool" type="string" value="shape"/>
)xml";

TEST(ToolCharacterization, theTextOfTheSavedButtonSettings) {
    const auto path = makeTmpSettingsFile();
    std::string all;
    for (const Row& row: ROWS) {
        SCOPED_TRACE(row.name);
        {
            Settings settings(path);
            *settings.getButtonConfig(BUTTON_STYLUS_ONE) =
                    ButtonConfig(row.type, Color(0xff123456U), TOOL_SIZE_THICK, DRAWING_TYPE_DEFAULT,
                                 ERASER_TYPE_WHITEOUT, STROKE_TYPE_DASHED);
            settings.save();
        }
        const std::string block = blockOf(path, "buttonConfig");
        const auto begin = block.find("    <data name=\"stylus\">");
        const auto end = block.find("    </data>\n", begin);
        ASSERT_NE(begin, std::string::npos) << block;
        all += block.substr(begin, end - begin);
    }
    EXPECT_EQ(all, SAVED_BUTTONS);
    fs::remove_all(path.parent_path());
}

/// A button's tool is used for the time of a gesture; afterwards the toolbar's tool is as before
TEST(ToolCharacterization, aTemporaryToolAndBack) {
    for (const Row& row: ROWS) {
        for (const Row& other: ROWS) {
            SCOPED_TRACE(std::string(row.name) + " then " + other.name);
            Settings settings{fs::path{}};
            StubListener listener;
            ToolHandler tools(&listener, &settings);
            tools.selectTool(row.type);
            const std::string caps = capsOf(tools);
            ButtonConfig cfg(other.type, std::nullopt, TOOL_SIZE_NONE, DRAWING_TYPE_DONT_CHANGE, ERASER_TYPE_NONE);
            cfg.initButton(&tools, BUTTON_STYLUS_ONE);

            EXPECT_TRUE(tools.pointActiveToolToButtonTool(BUTTON_STYLUS_ONE));
            cfg.applyNoChangeSettings(&tools, BUTTON_STYLUS_ONE);
            EXPECT_EQ(tools.getToolType(), other.type);
            EXPECT_EQ(tools.getToolbarToolType(), row.type);

            EXPECT_TRUE(tools.pointActiveToolToToolbarTool());
            EXPECT_EQ(tools.getToolType(), row.type);
            EXPECT_EQ(capsOf(tools), caps);
            EXPECT_FALSE(tools.pointActiveToolToToolbarTool());
        }
    }
}

class ToolCharacterizationControl: public ::testing::Test {
protected:
    void SetUp() override {
        GladeSearchpath paths;
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        control = std::make_unique<Control>(nullptr, &paths);
    }

    std::unique_ptr<Control> control;
};

/// The groups the style row shows for the toolbar's tool; "-" when the tool has no style row
std::string styleGroupsOf(const xoj::stylebar::ToolStyleProvider& provider) {
    if (!provider.isActive()) {
        EXPECT_EQ(provider.state().kind, xoj::stylebar::ContextKind::Hidden);
        return "-";
    }
    const auto s = provider.state();
    std::string out;
    auto add = [&out](bool value, const char* name) {
        if (value) {
            out += (out.empty() ? "" : " ");
            out += name;
        }
    };
    add(s.showStroke, "stroke");
    add(s.colorOnlyLabel, "colorOnly");
    add(s.fillMode == xoj::stylebar::FillMode::StrokeToggle, "fillToggle");
    add(s.fillMode == xoj::stylebar::FillMode::ShapeColor, "fillColor");
    add(s.showEraserMode, "eraser");
    add(s.showWidth, "width");
    add(s.showLineStyle, "line");
    add(s.showDrawingMode, "mode");
    add(s.showOpacity, "opacity");
    add(s.showFont, "font");
    add(s.showTextStyle, "textStyle");
    add(s.showTextColor, "textColor");
    add(s.showTextAlign, "align");
    add(s.showTextJustify, "justify");
    return out;
}

TEST_F(ToolCharacterizationControl, styleRowOfEveryTool) {
    const std::map<ToolType, const char*> expected{{TOOL_PEN, "stroke fillToggle width line mode"},
                                                   {TOOL_ERASER, "eraser width"},
                                                   {TOOL_HIGHLIGHTER, "stroke fillToggle width mode"},
                                                   {TOOL_TEXT, "font textStyle textColor align justify"},
                                                   {TOOL_LATEX, "stroke colorOnly"},
                                                   {TOOL_SHAPE, "stroke fillColor width line opacity"}};
    ToolHandler* tools = control->getToolHandler();
    WindowToolUi ui(*control);
    xoj::stylebar::ToolStyleProvider provider({*control->getToolHandler(), *control->getSettings(),
                                               control->getStyleController(), control->getToolController(), ui});
    for (const Row& row: ROWS) {
        SCOPED_TRACE(row.name);
        tools->selectTool(row.type);
        const auto it = expected.find(row.type);
        EXPECT_EQ(styleGroupsOf(provider), it == expected.end() ? "-" : it->second);
        if (it != expected.end()) {
            EXPECT_EQ(provider.state().targetKey, static_cast<size_t>(row.type) + 1);
        }
        // The style row follows the toolbar's tool, not a tool that a gesture switches to
        tools->pointActiveToolToToolType(TOOL_HAND);
        EXPECT_EQ(styleGroupsOf(provider), it == expected.end() ? "-" : it->second);
        tools->pointActiveToolToToolbarTool();
    }
}

TEST(ToolCharacterization, shortcuts) {
    const std::map<ToolType, const char*> expected{
            {TOOL_SMART_SELECT, "V"}, {TOOL_HAND, "G"},        {TOOL_PEN, "P"},
            {TOOL_HIGHLIGHTER, "H"},  {TOOL_ERASER, "E"},      {TOOL_TEXT, "I T"},
            {TOOL_LATEX, "M"},        {TOOL_IMAGE, "Shift+I"}, {TOOL_LASER_POINTER_PEN, "L"}};
    std::map<gint64, std::string> keys;
    for (const auto& binding: xoj::keys::bareKeyBindings()) {
        if (std::string(binding.action) == "win.select-tool") {
            std::string& label = keys[binding.target];
            label += (label.empty() ? "" : " ");
            label += binding.keyLabel;
        }
    }
    for (const Row& row: ROWS) {
        SCOPED_TRACE(row.name);
        const auto it = expected.find(row.type);
        EXPECT_EQ(keys[row.type], it == expected.end() ? "" : it->second);
    }
}

/// What a press does with the selected elements: without a key, and with Shift
TEST(ToolCharacterization, selectionAtPress) {
    using xoj::canvastool::SelectionAtPress;
    using Pair = std::pair<SelectionAtPress, SelectionAtPress>;
    constexpr auto ENDS = SelectionAtPress::ENDS;
    constexpr auto STAYS = SelectionAtPress::STAYS;
    constexpr auto PASSED_OVER = SelectionAtPress::PASSED_OVER;
    const std::map<ToolType, Pair> expected{{TOOL_HAND, {PASSED_OVER, PASSED_OVER}},
                                            {TOOL_SMART_SELECT, {STAYS, STAYS}},
                                            {TOOL_SELECT_RECT, {ENDS, PASSED_OVER}},
                                            {TOOL_SELECT_REGION, {ENDS, PASSED_OVER}},
                                            {TOOL_SELECT_MULTILAYER_RECT, {ENDS, PASSED_OVER}},
                                            {TOOL_SELECT_MULTILAYER_REGION, {ENDS, PASSED_OVER}},
                                            {TOOL_SELECT_OBJECT, {ENDS, PASSED_OVER}}};
    for (const Row& row: ROWS) {
        SCOPED_TRACE(row.name);
        const auto tool = xoj::canvastool::makeBuiltinTool(row.type);
        const auto it = expected.find(row.type);
        const Pair answer{tool->selectionAtPress({}), tool->selectionAtPress({.shift = true})};
        EXPECT_EQ(answer, it == expected.end() ? Pair(ENDS, ENDS) : it->second);
    }
}

}  // namespace
