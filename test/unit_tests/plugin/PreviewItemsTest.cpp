/*
 * Xournal++
 *
 * The items which a tool of a plugin returns as its preview (plugin/PreviewItems.h): what a list of Lua tables
 * becomes, and what a wrong one says
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <optional>
#include <string>

#include <gtest/gtest.h>

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include "model/Drawing.h"
#include "plugin/PreviewItems.h"
#include "plugin/api/Common.h"  // for ScriptError

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}

namespace {

class PreviewItemsTest: public ::testing::Test {
protected:
    void SetUp() override {
        L = luaL_newstate();
        luaL_openlibs(L);
    }
    void TearDown() override { lua_close(L); }

    /// What `return <chunk>` becomes. Sets `error` to the message of a refusal
    std::optional<std::shared_ptr<const Drawing>> read(const std::string& chunk) {
        error.clear();
        lua_settop(L, 0);
        if (luaL_dostring(L, ("return " + chunk).c_str()) != LUA_OK) {
            ADD_FAILURE() << lua_tostring(L, -1);
            return std::nullopt;
        }
        try {
            auto result = xoj::plugin::readPreview(L, 1);
            EXPECT_EQ(lua_gettop(L), 1) << "the stack is as before: " << chunk;
            return result;
        } catch (const xoj::plugin::ScriptError& e) {
            error = e.what();
            return std::nullopt;
        }
    }
    std::shared_ptr<const Drawing> drawing(const std::string& chunk) {
        auto result = read(chunk);
        EXPECT_EQ(error, "") << chunk;
        EXPECT_TRUE(result && *result) << chunk;
        return result && *result ? *result : nullptr;
    }
    std::string refusal(const std::string& chunk) {
        read(chunk);
        return error;
    }

    lua_State* L = nullptr;
    std::string error;
};

TEST_F(PreviewItemsTest, nilKeepsFalseAndAnEmptyListRemove) {
    EXPECT_FALSE(read("nil").has_value());
    EXPECT_EQ(error, "");
    for (const char* none: {"false", "{}"}) {
        const auto result = read(none);
        ASSERT_TRUE(result.has_value()) << none;
        EXPECT_FALSE(*result) << none;
    }
}

TEST_F(PreviewItemsTest, aPathOfPointsAndOneOfSteps) {
    const auto made = drawing(R"({
        {kind = "path", points = {{x = 1, y = 2}, {x = 3, y = 4}}, close = true, color = 0x102030, lineWidth = 3,
         fill = 0x405060, opacity = 0.5, fillOpacity = 0.5},
        {kind = "path", steps = {{"move", 0, 0}, {"line", 5, 0}, {"curve", 6, 1, 7, 2, 8, 3}, {"close"}}}})");
    ASSERT_TRUE(made);
    ASSERT_EQ(made->items().size(), 2U);
    const DrawingItem& points = made->items()[0];
    ASSERT_EQ(points.path.size(), 3U);
    EXPECT_EQ(points.path[0].type, PathStep::Type::Move);
    EXPECT_EQ(points.path[1].type, PathStep::Type::Line);
    EXPECT_EQ(points.path[1].to.x, 3);
    EXPECT_EQ(points.path[1].to.y, 4);
    EXPECT_EQ(points.path[2].type, PathStep::Type::Close);
    ASSERT_TRUE(points.stroke && points.fill);
    EXPECT_EQ(uint32_t{*points.stroke} & 0xffffff, 0x102030U);
    EXPECT_EQ(points.stroke->alpha, 128);
    EXPECT_EQ(points.fill->alpha, 64);
    EXPECT_EQ(points.width, 3);

    const DrawingItem& steps = made->items()[1];
    ASSERT_EQ(steps.path.size(), 4U);
    EXPECT_EQ(steps.path[2].type, PathStep::Type::Curve);
    EXPECT_EQ(steps.path[2].c2.x, 7);
    EXPECT_EQ(steps.path[2].to.y, 3);
    EXPECT_FALSE(steps.stroke);
    EXPECT_FALSE(steps.fill);
}

TEST_F(PreviewItemsTest, elementsAreAsForANewOne) {
    const auto made = drawing(R"({
        {kind = "shape", shape = "ellipse", x = 10, y = 20, width = 30, height = 40, color = 0xff0000},
        {kind = "shape", shape = "rectangle", x = 1, y = 2, width = 3, height = 4, fill = 0x00ff00},
        {kind = "text", text = "Hello", x = 5, y = 6}})");
    ASSERT_TRUE(made);
    ASSERT_EQ(made->items().size(), 3U);
    const DrawingItem& ellipse = made->items()[0];
    EXPECT_EQ(ellipse.type, DrawingItem::Type::Ellipse);
    EXPECT_EQ(ellipse.box.x, 10);
    EXPECT_EQ(ellipse.box.width, 30);
    EXPECT_EQ(ellipse.box.height, 40);
    EXPECT_EQ(made->items()[1].type, DrawingItem::Type::Path);
    // A text without a font and a color is black, in the font of a new text
    const DrawingItem& text = made->items()[2];
    EXPECT_EQ(text.type, DrawingItem::Type::Text);
    EXPECT_EQ(text.box.x, 5);
    EXPECT_EQ(text.box.y, 6);
    EXPECT_EQ(text.font.getName(), "Sans");
    EXPECT_EQ(text.font.getSize(), 12);
    ASSERT_TRUE(text.fill);
    EXPECT_EQ(uint32_t{*text.fill} & 0xffffff, 0U);
    EXPECT_EQ(text.fill->alpha, 0xff);
}

TEST_F(PreviewItemsTest, theMessages) {
    const std::pair<const char*, const char*> WRONG[] = {
            {"5", "the preview is a list of items, nil or false"},
            {R"("x")", "the preview is a list of items, nil or false"},
            {R"({kind = "path"})", "the preview is a list of items: put an item into braces, as in { item }"},
            {"{5}", "item 1: an item is a table with a \"kind\""},
            {"{{}}", "item 1: an item needs a \"kind\", such as \"path\""},
            {R"({{kind = "path"}})", "item 1 (path): a path needs \"points\" or \"steps\", one of the two"},
            {R"({{kind = "path", points = {}, steps = {}}})",
             "item 1 (path): a path needs \"points\" or \"steps\", one of the two"},
            {R"({{kind = "path", points = 1}})", "item 1 (path): \"points\" must be a list"},
            {R"({{kind = "path", steps = 1}})", "item 1 (path): \"steps\" must be a list"},
            {R"({{kind = "path", points = {{x = 1}}}})", "item 1 (path): point 1 needs x and y"},
            {R"({{kind = "path", points = {{x = 1, y = 2}, {x = 1, y = "2"}}}})",
             "item 1 (path): point 2: must be a finite number"},
            {R"({{kind = "path", points = {{x = 1, y = 0/0}}}})", "item 1 (path): point 1: must be a finite number"},
            {R"({{kind = "path", points = {{x = 1, y = math.huge}}}})",
             "item 1 (path): point 1: must be a finite number"},
            {R"({{kind = "path", points = {{x = 1, y = 2e5}}}})",
             "item 1 (path): the points of a path need numbers within +-100000"},
            {R"({{kind = "path", steps = {5}}})", "item 1 (path): step 1 must be a table such as { \"line\", x, y }"},
            {R"({{kind = "path", steps = {{"jump", 1, 2}}}})",
             "item 1 (path): step 1: a step is \"move\", \"line\", \"curve\" or \"close\""},
            {R"({{kind = "path", steps = {{"line", 1}}}})", "item 1 (path): step 1: \"line\" takes 2 numbers"},
            {R"({{kind = "path", steps = {{"line", 1, 2}}}})", "item 1 (path): a path has to start with a move"},
            {R"({{kind = "path", points = {}, size = 2}})", "item 1 (path): a path has no \"size\""},
            {R"({{kind = "path", points = {}, opacity = 2}})", "item 1 (path): \"opacity\" is a number from 0 to 1"},
            {R"({{kind = "path", points = {}, fillOpacity = -1}})",
             "item 1 (path): \"fillOpacity\" is a number from 0 to 1"},
            {R"({{kind = "path", points = {}, lineWidth = "1"}})",
             "item 1 (path): \"lineWidth\": must be a finite number"},
            {R"({{kind = "path", points = {{x = 0, y = 0}, {x = 1, y = 1}}, color = 0, lineWidth = 0}})",
             "item 1 (path): the line width has to be above 0 and at most 1000"},
            {R"({{kind = "path", points = {}, color = "red"}})",
             "item 1 (path): \"color\": must be a color such as 0xff0000, without an opacity: that is a property of its "
             "own"},
            {R"({{kind = "path", points = {}, close = 1}})",
             "item 1 (path): \"close\" is true or false, and goes with \"points\""},
            {R"({{kind = "path", steps = {}, close = true}})",
             "item 1 (path): \"close\" is true or false, and goes with \"points\""},
            {R"({{kind = "shape", shape = "arrow", points = {{x = 1, y = 1}, {x = 9, y = 9}}}})",
             "item 1 (shape): the preview draws the shapes \"rectangle\" and \"ellipse\", not \"arrow\""},
            {R"({{kind = "shape", shape = "rectangle", x = 1, y = 1, width = 2, height = 2, lineStyle = "dash"}})",
             "item 1 (shape): the preview cannot draw dashed lines (\"lineStyle\")"},
            {R"({{kind = "text", text = "a", x = 1, y = 1, bold = true}})",
             "item 1 (text): the preview of a text cannot draw \"bold\""},
            {R"({{kind = "path", points = {}}, {kind = "path"}})",
             "item 2 (path): a path needs \"points\" or \"steps\", one of the two"},
    };
    for (const auto& [chunk, message]: WRONG) {
        EXPECT_EQ(refusal(chunk), message) << chunk;
    }
}

}  // namespace

#endif
