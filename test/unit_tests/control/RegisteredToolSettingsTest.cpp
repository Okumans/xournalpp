/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * The registry of the tools, and the settings of the tools which are not the application's own, in the settings file
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>   // for ifstream
#include <iterator>  // for istreambuf_iterator
#include <memory>    // for make_unique
#include <optional>  // for optional
#include <string>    // for string

#include <glib.h>
#include <gtest/gtest.h>

#include "control/Tool.h"
#include "control/ToolHandler.h"
#include "control/canvastool/CanvasTool.h"
#include "control/canvastool/CanvasToolRegistry.h"
#include "control/settings/ButtonConfig.h"
#include "control/settings/Settings.h"
#include "util/Color.h"

#include "filesystem.h"

namespace {

class Listener: public ToolListener {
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

class PlainTool: public xoj::canvastool::CanvasTool {
public:
    explicit PlainTool(std::string id, ToolType type = TOOL_NONE): CanvasTool(std::move(id), spec_(type)) {}

private:
    static xoj::tool::ToolSpec spec_(ToolType type) {
        xoj::tool::ToolSpec spec;
        spec.type = type;
        spec.displayName = "Plain";
        spec.capabilities = TOOL_CAP_COLOR | TOOL_CAP_SIZE | TOOL_CAP_LINE_STYLE;
        return spec;
    }
};

constexpr const char* ID = "test.plain";

std::string blockOf(const fs::path& file, const std::string& name) {
    std::ifstream in(file, std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    const auto begin = text.find("  <data name=\"" + name + "\">");
    const auto end = text.find("\n  </data>\n", begin);
    return begin == std::string::npos || end == std::string::npos ? "" : text.substr(begin, end - begin);
}

fs::path newSettingsFile() {
    char* dir = g_dir_make_tmp("xoj-tools-XXXXXX", nullptr);
    fs::path path = fs::path(dir) / "settings.xml";
    g_free(dir);
    return path;
}

xoj::util::Registration add(ToolHandler& tools, const char* id = ID) {
    auto added = tools.getToolRegistry().add(std::make_unique<PlainTool>(id));
    EXPECT_TRUE(added);
    return added ? std::move(*added) : xoj::util::Registration();
}

TEST(ToolRegistry, refusesWhatCannotBeWritten) {
    xoj::canvastool::CanvasToolRegistry registry;
    auto refused = [&registry](const char* id, ToolType type = TOOL_NONE) {
        return !registry.add(std::make_unique<PlainTool>(id, type));
    };
    EXPECT_TRUE(refused(""));
    EXPECT_TRUE(refused("a,b"));
    EXPECT_TRUE(refused("bad\x01id"));
    EXPECT_TRUE(refused("bad\xffid"));
    EXPECT_TRUE(refused("none"));
    EXPECT_TRUE(refused("pen"));
    EXPECT_TRUE(refused("xournalpp.pen"));
    EXPECT_TRUE(refused("test.pen", TOOL_PEN));
    const auto first = registry.add(std::make_unique<PlainTool>(ID));
    EXPECT_TRUE(first);
    EXPECT_TRUE(refused(ID));
}

TEST(ToolRegistry, aRegistrationWhichOutlivesItDoesNothing) {
    std::optional<xoj::util::Registration> added;
    {
        xoj::canvastool::CanvasToolRegistry registry;
        added = registry.add(std::make_unique<PlainTool>(ID));
        ASSERT_TRUE(added);
    }
    added.reset();
}

/// A plugin is off: its tool's settings and the buttons which name it go through two more sessions unchanged
TEST(RegisteredToolSettings, ofAToolWhichIsNotThereStayInTheFile) {
    const auto path = newSettingsFile();
    {
        Settings settings(path);
        Listener listener;
        ToolHandler tools(&listener, &settings);
        auto plain = add(tools);
        ASSERT_TRUE(tools.selectTool(ID));
        tools.findTool(ID)->setSize(TOOL_SIZE_VERY_THICK);
        tools.findTool(ID)->setColor(Color(0xff00ff00U));
        auto* config = settings.getButtonConfig(BUTTON_STYLUS_ONE);
        *config = ButtonConfig(TOOL_PEN, Color(0xff123456U), TOOL_SIZE_THICK, DRAWING_TYPE_DONT_CHANGE,
                               ERASER_TYPE_NONE, STROKE_TYPE_DASHED);
        config->setTool(ID, "Plain");
        tools.saveState();
        settings.save();
    }
    const std::string toolsBlock = blockOf(path, "tools");
    const std::string buttons = blockOf(path, "buttonConfig");
    EXPECT_NE(toolsBlock.find("<data name=\"test.plain\">"), std::string::npos) << toolsBlock;
    // What an older version reads of the button: no tool
    EXPECT_NE(buttons.find("<attribute name=\"tool\" type=\"string\" value=\"none\"/>"), std::string::npos) << buttons;
    EXPECT_NE(buttons.find("<attribute name=\"registeredTool\" type=\"string\" value=\"test.plain\"/>"),
              std::string::npos)
            << buttons;

    std::string withoutIt;
    for (int session = 0; session < 2; ++session) {
        SCOPED_TRACE(session);
        Settings settings(path);
        ASSERT_TRUE(settings.load());
        Listener listener;
        ToolHandler tools(&listener, &settings);
        tools.loadState();
        tools.loadButtonSettings();
        tools.stopAwaitingTool();
        EXPECT_EQ(tools.activeCanvasTool().id(), "xournalpp.smartSelect");
        EXPECT_FALSE(tools.hasButtonTool(BUTTON_STYLUS_ONE));
        tools.saveState();
        settings.save();
        EXPECT_EQ(blockOf(path, "buttonConfig"), buttons);
        const std::string now = blockOf(path, "tools");
        const auto entry = toolsBlock.substr(toolsBlock.find("<data name=\"registered\">"));
        EXPECT_NE(now.find(entry.substr(0, entry.find("</data>"))), std::string::npos) << now;
        if (session > 0) {
            EXPECT_EQ(now, withoutIt);
        }
        withoutIt = now;
    }

    // The plugin is on again
    Settings settings(path);
    ASSERT_TRUE(settings.load());
    Listener listener;
    ToolHandler tools(&listener, &settings);
    tools.loadState();
    tools.loadButtonSettings();
    auto plain = add(tools);
    ASSERT_NE(tools.findTool(ID), nullptr);
    EXPECT_EQ(tools.findTool(ID)->getSize(), TOOL_SIZE_VERY_THICK);
    EXPECT_EQ(tools.findTool(ID)->getColor(), Color(0xff00ff00U));
    ASSERT_TRUE(tools.hasButtonTool(BUTTON_STYLUS_ONE));
    ASSERT_TRUE(tools.pointActiveToolToButtonTool(BUTTON_STYLUS_ONE));
    settings.getButtonConfig(BUTTON_STYLUS_ONE)->applyNoChangeSettings(&tools, BUTTON_STYLUS_ONE);
    EXPECT_EQ(tools.activeCanvasTool().id(), ID);
    fs::remove_all(path.parent_path());
}

/// Black would take the place of the colour of the tool although nobody chose it
TEST(RegisteredToolSettings, aButtonHasNoColorOfItsOwnUntilOneIsChosen) {
    const auto path = newSettingsFile();
    Settings settings(path);
    Listener listener;
    ToolHandler tools(&listener, &settings);
    auto plain = add(tools);
    tools.findTool(ID)->setColor(Color(0xff00ff00U));
    settings.getButtonConfig(BUTTON_STYLUS_ONE)->setTool(ID, "Plain");
    tools.loadButtonSettings();
    ASSERT_TRUE(tools.pointActiveToolToButtonTool(BUTTON_STYLUS_ONE));
    settings.getButtonConfig(BUTTON_STYLUS_ONE)->applyNoChangeSettings(&tools, BUTTON_STYLUS_ONE);
    EXPECT_EQ(tools.getColor(), Color(0xff00ff00U));
    fs::remove_all(path.parent_path());
}

TEST(RegisteredToolSettings, theToolInUseIsRestoredIfItIsThereInTime) {
    const auto path = newSettingsFile();
    {
        Settings settings(path);
        Listener listener;
        ToolHandler tools(&listener, &settings);
        auto plain = add(tools);
        ASSERT_TRUE(tools.selectTool(ID));
        tools.saveState();
        settings.save();
    }
    for (const bool inTime: {true, false}) {
        SCOPED_TRACE(inTime);
        Settings settings(path);
        ASSERT_TRUE(settings.load());
        Listener listener;
        ToolHandler tools(&listener, &settings);
        tools.loadState();
        if (!inTime) {
            tools.stopAwaitingTool();
        }
        auto plain = add(tools);
        EXPECT_EQ(tools.activeCanvasTool().id() == ID, inTime);
    }
    fs::remove_all(path.parent_path());
}

}  // namespace
