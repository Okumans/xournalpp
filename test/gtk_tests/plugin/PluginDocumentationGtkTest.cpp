/*
 * Xournal++
 *
 * docs/plugins: the examples are scripts which load
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "control/toolstyle/ToolController.h"

#include "InstalledPluginFixture.h"
#include "LuaApiFixture.h"
#include "WaitFor.h"
#include "config-test.h"

#ifdef ENABLE_PLUGINS

namespace {

const fs::path PROJECT{std::u8string(PROJECT_SOURCE_DIR)};

std::string textOf(const fs::path& file) {
    std::ifstream in(file);
    std::ostringstream text;
    text << in.rdbuf();
    EXPECT_FALSE(text.str().empty()) << file;
    return text.str();
}

std::string pageOf(const char* name) { return textOf(PROJECT / "docs" / "plugins" / name); }

std::vector<std::string> examples(const char* name) {
    const std::string page = pageOf(name);
    const std::string begin = "```lua\n";
    std::vector<std::string> found;
    for (size_t at = page.find(begin); at != std::string::npos; at = page.find(begin, at)) {
        at += begin.size();
        found.push_back(page.substr(at, page.find("```", at) - at));
    }
    return found;
}

class PluginDocumentation: public LuaApiTest {
protected:
    void SetUp() override {
        LuaApiTest::SetUp();
        destroyMessageDialogs();
    }
};

TEST_F(PluginDocumentation, everyExampleOfAFormLoads) {
    const auto all = examples("forms.md");
    ASSERT_GE(all.size(), 5U);
    const std::string stamp = (PROJECT / "plugins" / "DrawingTools" / "stamp.png").string();
    for (const std::string& example: all) {
        // A plugin brings its pictures along
        TestPlugin& p = load("for _, name in ipairs{ 'stamp.png', 'note.png' } do\n"
                             "  local from = assert(io.open([==[" +
                                     stamp +
                                     "]==], 'rb'))\n"
                                     "  local to = assert(io.open(resultFile:gsub('[^/]*$', name), 'wb'))\n"
                                     "  to:write(from:read('a')); to:close(); from:close()\nend\n" +
                                     example,
                             "api=2\npermissions=files\n");
        EXPECT_TRUE(p.valid()) << p.loadProblem() << "\n" << example;
        plugins.clear();
    }
}

/// The tool of each example is pressed and dragged: its items are read, and a wrong one would be a message
TEST_F(PluginDocumentation, everyExampleOfADrawingDraws) {
    const auto all = examples("drawing.md");
    ASSERT_EQ(all.size(), 2U);
    for (const std::string& example: all) {
        TestPlugin& p = load(example, "api=2\npermissions=\n");
        ASSERT_TRUE(p.valid()) << p.loadProblem() << "\n" << example;
        ASSERT_TRUE(control->getToolController().selectTool("test.example")) << example;
        pump();
        view->onButtonPressEvent(pos(100, 200));
        view->onMotionNotifyEvent(pos(220, 130));
        xoj::test::runMainLoop();  // `move` runs with a frame
        EXPECT_TRUE(messageDialogs().empty()) << example;
        view->onButtonReleaseEvent(pos(220, 130));
        pump();
        ASSERT_TRUE(control->getToolController().selectTool("xournalpp.pen"));
        plugins.clear();
    }
}

TEST_F(PluginDocumentation, theStampIsTheOneWhichIsShipped) {
    EXPECT_NE(pageOf("forms.md").find(textOf(PROJECT / "plugins" / "DrawingTools" / "stamp.lua")), std::string::npos);
}

TEST_F(PluginDocumentation, everyExampleOfAPanelLoads) {
    const auto all = examples("panels.md");
    ASSERT_EQ(all.size(), 7U);
    for (const std::string& example: all) {
        TestPlugin& p = load(example, "api=2\npermissions=\n");
        EXPECT_TRUE(p.valid()) << p.loadProblem() << "\n" << example;
        pump();
        EXPECT_TRUE(messageDialogs().empty()) << example;
        plugins.clear();
    }
}

TEST_F(PluginDocumentation, theFlashcardsAreThoseWhichAreShipped) {
    EXPECT_NE(pageOf("panels.md").find(textOf(PROJECT / "plugins" / "Flashcards" / "main.lua")), std::string::npos);
}

TEST_F(PluginDocumentation, theHeadingsAreThoseWhichAreShipped) {
    EXPECT_NE(pageOf("panels.md").find(textOf(PROJECT / "plugins" / "Headings" / "main.lua")), std::string::npos);
}

}  // namespace

#endif
