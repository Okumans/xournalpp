/*
 * Xournal++
 *
 * docs/plugins/forms.md: its examples are scripts which load
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "InstalledPluginFixture.h"
#include "LuaApiFixture.h"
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

std::vector<std::string> examples() {
    const std::string page = textOf(PROJECT / "docs" / "plugins" / "forms.md");
    const std::string begin = "```lua\n";
    std::vector<std::string> found;
    for (size_t at = page.find(begin); at != std::string::npos; at = page.find(begin, at)) {
        at += begin.size();
        found.push_back(page.substr(at, page.find("```", at) - at));
    }
    return found;
}

class FormsDocumentation: public LuaApiTest {
protected:
    void SetUp() override {
        LuaApiTest::SetUp();
        destroyMessageDialogs();
    }
};

TEST_F(FormsDocumentation, everyExampleLoads) {
    const auto all = examples();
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

TEST_F(FormsDocumentation, theStampIsTheOneWhichIsShipped) {
    EXPECT_NE(textOf(PROJECT / "docs" / "plugins" / "forms.md")
                      .find(textOf(PROJECT / "plugins" / "DrawingTools" / "stamp.lua")),
              std::string::npos);
}

}  // namespace

#endif
