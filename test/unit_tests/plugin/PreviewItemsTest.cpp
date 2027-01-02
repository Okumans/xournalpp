/*
 * Xournal++
 *
 * The items which a tool of a plugin returns as its preview (plugin/PreviewItems.h): what a list of Lua tables
 * becomes, and what a wrong one says
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>

#include <glib.h>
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
            auto result = xoj::plugin::readPreview(L, 1, rules);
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
    xoj::plugin::ItemRules rules;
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
             "item 1 (path): step 1: a step is \"move\", \"line\", \"curve\", \"arc\" or \"close\""},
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
             "item 1 (path): \"color\": must be a color such as 0xff0000, without an opacity: that is a property of "
             "its "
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

/// A tool's preview may be a list of this item, or of a group of `inside`
std::string group(const std::string& fields, const std::string& inside) {
    return "{{kind = \"group\", " + fields + inside + "}}";
}
constexpr const char* LINE = "{kind = \"path\", points = {0, 0, 10, 0}, color = 0, lineWidth = 2}";

TEST_F(PreviewItemsTest, pointsAsPlainNumbers) {
    const auto tables = drawing(R"({{kind = "path", points = {{x = 1, y = 2}, {x = 3, y = 4}}, close = true}})");
    const auto plain = drawing(R"({{kind = "path", points = {1, 2, 3, 4}, close = true}})");
    ASSERT_TRUE(tables && plain);
    ASSERT_EQ(plain->items()[0].path.size(), 3U);
    for (size_t i = 0; i < 3; ++i) {
        EXPECT_EQ(plain->items()[0].path[i].type, tables->items()[0].path[i].type);
        EXPECT_EQ(plain->items()[0].path[i].to.x, tables->items()[0].path[i].to.x);
        EXPECT_EQ(plain->items()[0].path[i].to.y, tables->items()[0].path[i].to.y);
    }
    EXPECT_EQ(refusal("{{kind = 'path', points = {1, 2, 3}}}"), "item 1 (path): \"points\" has an x without a y");
    EXPECT_EQ(refusal("{{kind = 'path', points = {1, 2, 3, 0/0}}}"), "item 1 (path): point 2: must be a finite number");
    EXPECT_EQ(refusal("{{kind = 'path', points = {1, 2, {x = 1, y = 1}, 4}}}"),
              "item 1 (path): point 2: must be a finite number");
    EXPECT_EQ(refusal("{{kind = 'path', points = {1, 2e5}}}"),
              "item 1 (path): the points of a path need numbers within +-100000");
}

TEST_F(PreviewItemsTest, arcs) {
    const auto circle = drawing(R"({{kind = "path", steps = {{"arc", 50, 60, 10, 0, 360}}, color = 0}})");
    ASSERT_TRUE(circle);
    const auto& path = circle->items()[0].path;
    ASSERT_EQ(path.size(), 9U);
    EXPECT_EQ(path[0].type, PathStep::Type::Move);
    for (const auto& step: path) {
        EXPECT_NEAR(std::hypot(step.to.x - 50, step.to.y - 60), 10, 1e-9);
    }
    // Clockwise on the screen from the right: a quarter ends below the centre, and a line leads to the start
    const auto quarter = drawing(R"({{kind = "path", steps = {{"move", 0, 0}, {"arc", 0, 0, 10, 0, 90}}}})");
    ASSERT_TRUE(quarter);
    EXPECT_EQ(quarter->items()[0].path[1].type, PathStep::Type::Line);
    EXPECT_NEAR(quarter->items()[0].path[1].to.x, 10, 1e-9);
    EXPECT_NEAR(quarter->items()[0].path.back().to.x, 0, 1e-9);
    EXPECT_NEAR(quarter->items()[0].path.back().to.y, 10, 1e-9);
    // On over 360; more than a circle is one; huge angles do not take for ever
    const auto over = drawing(R"({{kind = "path", steps = {{"arc", 0, 0, 10, 90, 0}}}})");
    ASSERT_TRUE(over);
    EXPECT_EQ(over->items()[0].path.size(), 7U);
    for (const char* angles: {"0, 100000", "-1e9, 1e9", "1e9, -1e9"}) {
        const auto made = drawing("{{kind = 'path', steps = {{'arc', 0, 0, 10, " + std::string(angles) + "}}}}");
        ASSERT_TRUE(made);
        EXPECT_LE(made->items()[0].path.size(), 9U) << angles;
    }
    EXPECT_EQ(refusal(R"({{kind = "path", steps = {{"arc", 0, 0, -1, 0, 9}}}})"),
              "item 1 (path): step 1: the radius of an arc must not be negative");
    EXPECT_EQ(refusal(R"({{kind = "path", steps = {{"arc", 0, 0, 1e8, 0, 90}}}})"),
              "item 1 (path): the points of a path need numbers within +-100000");
    EXPECT_EQ(refusal(R"({{kind = "path", steps = {{"arc", 0, 0, 1, 0, 0/0}}}})"),
              "item 1 (path): step 1: must be a finite number");
    EXPECT_EQ(refusal(R"({{kind = "path", steps = {{"arc", 0, 0, 1, math.huge, 0}}}})"),
              "item 1 (path): step 1: must be a finite number");
}

TEST_F(PreviewItemsTest, groups) {
    // Moved, turned by a quarter and twice as large; the line width grows too
    const auto made = drawing(group("x = 100, y = 50, angle = 90, scale = 2, ", LINE));
    ASSERT_TRUE(made);
    ASSERT_EQ(made->items().size(), 1U);
    ASSERT_TRUE(made->items()[0].place);
    EXPECT_NEAR(made->bounds().minX, 98, 1e-9);
    EXPECT_NEAR(made->bounds().maxX, 102, 1e-9);
    EXPECT_NEAR(made->bounds().minY, 48, 1e-9);
    EXPECT_NEAR(made->bounds().maxY, 72, 1e-9);
    // A group in a group; the clip of the outer one holds
    const auto nested = drawing(group("x = 10, clip = {x = 0, y = -5, width = 8, height = 10}, ",
                                      "{kind = 'group', y = 1, " + std::string(LINE) + "}, " + LINE));
    ASSERT_TRUE(nested);
    ASSERT_EQ(nested->items().size(), 2U);
    EXPECT_EQ(nested->items()[0].place->clips.size(), 1U);
    EXPECT_NEAR(nested->bounds().maxX, 18, 1e-9);
    EXPECT_NEAR(nested->bounds().maxY, 2, 1e-9);

    // Nothing is left of one which is scaled away, but its mistakes are named
    const auto gone = read(group("scale = 0, ", LINE));
    ASSERT_TRUE(gone && *gone);
    EXPECT_FALSE((*gone)->bounds().isValid());
    EXPECT_EQ(refusal(group("scale = 0, ", "{kind = 'path'}")),
              "item 1 (group): item 1 (path): a path needs \"points\" or \"steps\", one of the two");
    EXPECT_TRUE(drawing(group("", "")));
}

TEST_F(PreviewItemsTest, aWrongGroupIsNamed) {
    const std::pair<std::string, const char*> WRONG[] = {
            {group("size = 1, ", ""), "item 1 (group): a group has no \"size\""},
            {"{{kind = 'group', [3] = 1}}", "item 1 (group): the list of a group has a hole: item 1 is nil"},
            {group("x = 0/0, ", ""), "item 1 (group): \"x\": must be a finite number"},
            {group("y = -math.huge, ", ""), "item 1 (group): \"y\": must be a finite number"},
            {group("angle = 1e300, ", ""), "item 1 (group): \"angle\": must be a finite number"},
            {group("scale = -1, ", ""), "item 1 (group): \"scale\" is a number from 0 to 1000000"},
            {group("scale = 1e7, ", ""), "item 1 (group): \"scale\" is a number from 0 to 1000000"},
            {group("scale = 1e5, ", "{kind = 'group', scale = 1e5}"),
             "item 1 (group): item 1 (group): the groups scale by more than 1000000 together"},
            {group("scale = 1e6, ", LINE), "item 1 (group): item 1 (path): the group puts it outside of +-100000"},
            {group("x = 1e8, ", LINE), "item 1 (group): item 1 (path): the group puts it outside of +-100000"},
            {group("clip = 1, ", ""),
             "item 1 (group): \"clip\" is a box such as { x = 0, y = 0, width = 10, height = 10 }"},
            {group("clip = {x = 0}, ", ""), "item 1 (group): \"clip\": a box needs x, y, width and height"},
            {group("clip = {x = 0, y = 0, width = -1, height = 1}, ", ""),
             "item 1 (group): \"clip\": the width and height of a box are not negative"},
            {group("clip = {x = 0, y = 0, width = 0/0, height = 1}, ", ""),
             "item 1 (group): \"clip\": \"width\": must be a finite number"},
            {group("", "5"), "item 1 (group): item 1: an item is a table with a \"kind\""},
    };
    for (const auto& [chunk, message]: WRONG) {
        EXPECT_EQ(refusal(chunk), message) << chunk;
    }
}

/// The two sets of limits: of a preview, which the rules have without a word, and of an area
constexpr std::pair<const char*, Drawing::Limits> PLACES[] = {{"preview", Drawing::PREVIEW_LIMITS},
                                                              {"area", Drawing::AREA_LIMITS}};

/// A script can put a table into itself, or name one any number of times
TEST_F(PreviewItemsTest, deepSelfContainingAndRepeatedItemsAreRefusedSoon) {
    const auto nest = [](int depth) {
        return "(function() local g = {kind = 'group'} for _ = 2, " + std::to_string(depth) +
               " do g = {kind = 'group', g} end return {g} end)()";
    };
    EXPECT_TRUE(drawing(nest(Drawing::MAX_GROUP_DEPTH)));
    EXPECT_NE(refusal(nest(Drawing::MAX_GROUP_DEPTH + 1)).find("groups go at most 8 deep"), std::string::npos);
    EXPECT_NE(refusal(nest(100000)).find("groups go at most 8 deep"), std::string::npos);

    for (const auto& [place, limits]: PLACES) {
        SCOPED_TRACE(place);
        rules.limits = limits;
        const auto started = std::chrono::steady_clock::now();
        EXPECT_NE(refusal("(function() local g = {kind = 'group'} g[1] = g return {g} end)()").find("at most 8 deep"),
                  std::string::npos);
        EXPECT_NE(refusal("(function() local g = {kind = 'group'} for i = 1, 500 do g[i] = g end return {g} end)()")
                          .find("at most 8 deep"),
                  std::string::npos);
        // Three deep, 100 times each: a million items
        EXPECT_NE(refusal("(function() local g = {kind = 'group'} for _ = 1, 3 do local p = {kind = 'group'} "
                          "for i = 1, 100 do p[i] = g end g = p end return {g} end)()")
                          .find("at most " + std::to_string(limits.items) + " items, those of its groups included"),
                  std::string::npos)
                << error;
        EXPECT_NE(refusal("(function() local p = {kind = 'path', points = {}} "
                          "for i = 1, 6000 do p.points[i] = 1 end "
                          "local g = {kind = 'group'} for i = 1, 900 do g[i] = p end return {g} end)()")
                          .find("the paths of a drawing have at most " + std::to_string(limits.steps) +
                                " steps together"),
                  std::string::npos)
                << error;
        EXPECT_NE(refusal("(function() local t = {kind = 'text', text = ('a'):rep(10000)} "
                          "local g = {kind = 'group'} for i = 1, 900 do g[i] = t end return {g} end)()")
                          .find("the texts of a drawing have at most 10000 bytes together"),
                  std::string::npos);
        EXPECT_NE(refusal("(function() local p = {} for i = 1, 1000000 do p[i] = 1 end "
                          "return {{kind = 'path', points = p}} end)()")
                          .find("\"points\" has more than " + std::to_string(limits.steps) + " points"),
                  std::string::npos);
        EXPECT_LT(std::chrono::steady_clock::now() - started, std::chrono::seconds(20));
    }
}

TEST_F(PreviewItemsTest, theLimitsOfEachPlace) {
    const auto dots = [](size_t n) {
        return "(function() local l = {} for i = 1, " + std::to_string(n) +
               " do l[i] = {kind = 'path', points = {}} end return l end)()";
    };
    const auto line = [](size_t n, const char* close) {
        return "(function() local p = {} for i = 1, " + std::to_string(2 * n) +
               " do p[i] = i % 100 end return {{kind = 'path', color = 0, points = p, close = " + close + "}} end)()";
    };
    EXPECT_EQ(rules.limits.items, 1000U) << "what a tool gets";
    EXPECT_EQ(rules.limits.steps, 4000U);
    EXPECT_EQ(refusal(dots(1001)), "a drawing has at most 1000 items");
    for (const auto& [place, limits]: PLACES) {
        SCOPED_TRACE(place);
        rules.limits = limits;
        const std::string steps = std::to_string(limits.steps);
        EXPECT_TRUE(drawing(dots(limits.items)));
        EXPECT_EQ(refusal(dots(limits.items + 1)), "a drawing has at most " + std::to_string(limits.items) + " items");
        EXPECT_TRUE(drawing(line(limits.steps, "false")));
        EXPECT_EQ(refusal(line(limits.steps, "true")),
                  "item 1 (path): the paths of a drawing have at most " + steps + " steps together");
        EXPECT_EQ(refusal(line(limits.steps + 1, "false")),
                  "item 1 (path): \"points\" has more than " + steps + " points");
        // An arc is several steps
        EXPECT_EQ(refusal("(function() local s = {} for i = 1, 3000 do s[i] = {'arc', 0, 0, 1, 0, 360} end "
                          "return {{kind = 'path', steps = s}} end)()"),
                  "item 1 (path): the paths of a drawing have at most " + steps + " steps together");
    }
}

/// Cairo goes into an error state for huge letters, so their size counts with the scale of the groups
TEST_F(PreviewItemsTest, theFontSizeCountsWithTheScaleOfTheGroups) {
    const auto scaled = [](const char* scale, const char* size) {
        return "{{kind = 'group', scale = " + std::string(scale) +
               ", {kind = 'text', text = 'a', x = 0, y = 0, font = {name = 'Sans', size = " + size + "}}}}";
    };
    EXPECT_TRUE(drawing(scaled("10", "100")));
    EXPECT_TRUE(drawing("{{kind = 'group', angle = 33, {kind = 'text', text = 'a', x = 0, y = 0, "
                        "font = {name = 'Sans', size = 1000}}}}"));
    EXPECT_EQ(refusal(scaled("10", "101")), "item 1 (group): item 1 (text): the font size, with the scale of the "
                                            "groups around it, has to be at most 1000 points");
}

/// Each pixel of a gradient costs far more than that of a color
TEST_F(PreviewItemsTest, gradientsHaveALimitOfTheirOwn) {
    const auto many = [](size_t n) {
        return "(function() local p = {kind = 'path', points = {0, 0, 9, 0, 9, 9}, fill = {from = {x = 0, y = 0}, "
               "to = {x = 9, y = 9}, stops = {{color = 0}, {color = 1}}}} local l = {} for i = 1, " +
               std::to_string(n) + " do l[i] = p end return l end)()";
    };
    for (const auto& [place, limits]: PLACES) {
        SCOPED_TRACE(place);
        rules.limits = limits;
        EXPECT_TRUE(drawing(many(limits.gradients)));
        EXPECT_EQ(refusal(many(limits.gradients + 1)),
                  "item " + std::to_string(limits.gradients + 1) + " (path): a drawing has at most " +
                          std::to_string(limits.gradients) + " items with a gradient");
    }
    EXPECT_EQ(Drawing::PREVIEW_LIMITS.gradients, 40U);
    EXPECT_EQ(Drawing::AREA_LIMITS.gradients, 160U);
}

/// One name of a megabyte, named by many texts, is refused before it is copied for each
TEST_F(PreviewItemsTest, aLongFontNameIsRefusedBeforeItIsCopied) {
    const auto started = std::chrono::steady_clock::now();
    EXPECT_EQ(refusal("(function() local f = {name = ('a'):rep(1000000), size = 9} local l = {} for i = 1, 1000 do "
                      "l[i] = {kind = 'text', text = 'a', x = 0, y = 0, font = f} end return l end)()"),
              "item 1 (text): the font needs a name of at most 200 bytes");
    EXPECT_LT(std::chrono::steady_clock::now() - started, std::chrono::seconds(5));
}

TEST_F(PreviewItemsTest, aHoleInTheListOfAGroupIsNamed) {
    const std::string dot = "{kind = 'path', points = {}}";
    EXPECT_EQ(refusal("{{kind = 'group', " + dot + ", nil, " + dot + "}}"),
              "item 1 (group): the list of a group has a hole: item 2 is nil");
    EXPECT_EQ(refusal("{{kind = 'group', [1] = " + dot + ", [1000000000] = " + dot + "}}"),
              "item 1 (group): the list of a group has a hole: item 2 is nil");
    EXPECT_TRUE(drawing("{{kind = 'group', " + dot + ", nil}}"));
    EXPECT_EQ(refusal("{{kind = 'group', clip = {0, 0, 1, 1}}}"),
              "item 1 (group): \"clip\": a box needs x, y, width and height");
}

/// What is scaled to nothing is read like all else, so that a mistake does not wait for the scale to grow
TEST_F(PreviewItemsTest, theItemsOfAGroupScaledToNothingAreChecked) {
    const auto hidden = [](const std::string& item) { return "{{kind = 'group', scale = 0, " + item + "}}"; };
    EXPECT_NE(refusal(hidden("{kind = 'path', points = {0, 0, 1, 1}, color = 0, lineWidth = -5}")).find("line width"),
              std::string::npos)
            << error;
    EXPECT_NE(refusal(hidden("{kind = 'path', points = {0, 0, 9e8, 1}, color = 0}")).find("+-100000"),
              std::string::npos)
            << error;
    EXPECT_NE(refusal(hidden("{kind = 'group', scale = 1e6, {kind = 'path', points = {9e8, 0}}}")).find("+-100000"),
              std::string::npos)
            << error;
}

/// A message is short and UTF-8 whatever the bytes of a script are, and a zero byte does not end a name
TEST_F(PreviewItemsTest, messagesAboutStrangeNames) {
    for (const char* chunk: {"{{kind = '\\255\\254'}}", "{{kind = ('k'):rep(20000000)}}",
                             "{{kind = 'path', points = {}, ['\\255' .. ('f'):rep(1000)] = 1}}"}) {
        const std::string message = refusal(chunk);
        EXPECT_NE(message, "") << chunk;
        EXPECT_LT(message.size(), 200U) << chunk;
        EXPECT_TRUE(g_utf8_validate(message.data(), static_cast<gssize>(message.size()), nullptr)) << message;
    }
    EXPECT_NE(refusal("{{kind = 'path\\0x', points = {}}}"), "");
    EXPECT_NE(refusal("{{kind = 'path', points = {}, ['color\\0x'] = 1}}"), "");
}

TEST_F(PreviewItemsTest, anArcIsAFullCircleOnlyWhenItSaysSo) {
    const auto steps = [&](const std::string& angles) {
        return drawing("{{kind = 'path', steps = {{'arc', 0, 0, 10, " + angles + "}}}}")->items()[0].path.size();
    };
    EXPECT_EQ(steps("0, 360"), 9U);
    EXPECT_EQ(steps("10, 1000"), 9U);
    EXPECT_EQ(steps("90, 90"), 1U) << "the line to its start, and nothing more";
    EXPECT_EQ(steps("90, 90 - 1e-13"), 1U) << "the same direction but for rounding";
    EXPECT_EQ(steps("360, 0"), 1U);
    EXPECT_EQ(steps("90, 0"), 7U);
}

TEST_F(PreviewItemsTest, textSizeRefusesWhatATextItemRefuses) {
    std::string problem;
    const XojFont huge("Sans", 1000);
    for (const size_t letters: {size_t{1000}, size_t{3000}, size_t{5000}, size_t{10000}}) {
        const std::string words(letters, 'W');
        EXPECT_FALSE(Drawing::textSize(words, huge, 0, problem)) << letters;
        EXPECT_EQ(problem, "the text is too large to be laid out") << letters;
        EXPECT_EQ(refusal("{{kind = 'text', text = ('W'):rep(" + std::to_string(letters) +
                          "), x = 0, y = 0, font = {name = 'Sans', size = 1000}}}"),
                  "item 1 (text): the text is too large to be laid out");
    }
    // Measured smaller first, and accepted, with the size which grows with the letters
    const auto small = Drawing::textSize(std::string(1000, 'W'), XojFont("Sans", 10), 0, problem);
    const auto large = Drawing::textSize(std::string(1000, 'W'), XojFont("Sans", 100), 0, problem);
    ASSERT_TRUE(small && large) << problem;
    EXPECT_NEAR(large->x, 10 * small->x, 0.01 * large->x);
}

TEST_F(PreviewItemsTest, gradients) {
    const auto made = drawing(R"({
        {kind = "path", points = {0, 0, 10, 0, 10, 10}, opacity = 0.5,
         fill = {from = {x = 0, y = 0}, to = {x = 10, y = 0},
                 stops = {{color = 0xff0000}, {color = 0x00ff00, opacity = 0.5}, {color = 0x0000ff}}}},
        {kind = "path", steps = {{"arc", 0, 0, 5, 0, 360}},
         fill = {center = {x = 1, y = 2}, radius = 5, stops = {{color = 0, at = 0.25}, {color = 1, at = 1}}}}})");
    ASSERT_TRUE(made);
    const auto& linear = *made->items()[0].gradient;
    EXPECT_FALSE(linear.radial);
    ASSERT_EQ(linear.stops.size(), 3U);
    EXPECT_EQ(linear.stops[1].at, 0.5);
    EXPECT_EQ(linear.stops[0].color.alpha, 128);
    EXPECT_EQ(linear.stops[1].color.alpha, 64);
    const auto& radial = *made->items()[1].gradient;
    EXPECT_TRUE(radial.radial);
    EXPECT_EQ(radial.from.y, 2);
    EXPECT_EQ(radial.stops[0].at, 0.25);

    const auto filled = [](const std::string& fill) {
        return "{{kind = 'path', points = {0, 0, 1, 1}, fill = " + fill + "}}";
    };
    const std::string two = "stops = {{color = 0}, {color = 1}}";
    const std::string along = "from = {x = 0, y = 0}, to = {x = 1, y = 0}, ";
    const std::pair<std::string, const char*> WRONG[] = {
            {"{}", "a gradient has \"from\" and \"to\", or \"center\" and \"radius\""},
            {"{size = 1}", "a gradient has no \"size\""},
            {"{center = {x = 0, y = 0}, " + two + "}",
             "a gradient has \"from\" and \"to\", or \"center\" and \"radius\""},
            {"{center = {x = 0, y = 0}, radius = 0, " + two + "}",
             "a gradient needs points within +-100000, and a radius above 0"},
            {"{center = {x = 0, y = 0}, radius = 0/0, " + two + "}", "\"radius\": must be a finite number"},
            {"{from = {x = 0}, to = {x = 1, y = 0}, " + two + "}", "\"from\" needs x and y"},
            {"{from = {x = 2e5, y = 0}, to = {x = 1, y = 0}, " + two + "}",
             "a gradient needs points within +-100000, and a radius above 0"},
            {"{" + along + "stops = {{color = 0}}}", "\"stops\" is a list of 2 to 16 stops"},
            {"{" + along + "stops = 5}", "\"stops\" is a list of 2 to 16 stops"},
            {"{" + along + "stops = {{color = 0}, 5}}", "stop 2: a stop is a table with a \"color\""},
            {"{" + along + "stops = {{color = 0}, {at = 1}}}", "stop 2: a stop is a table with a \"color\""},
            {"{" + along + "stops = {{color = 0}, {color = 'red'}}}", "stop 2: \"color\": must be a color"},
            {"{" + along + "stops = {{color = 0, at = 0/0}, {color = 1}}}", "stop 1: \"at\": must be a finite number"},
            {"{" + along + "stops = {{color = 0, at = 0.5}, {color = 1, at = 0.4}}}",
             "the stops of a gradient are at places from 0 to 1, in their order"},
            {"{" + along + "stops = {{color = 0, at = -1}, {color = 1}}}",
             "the stops of a gradient are at places from 0 to 1"},
    };
    for (const auto& [fill, message]: WRONG) {
        EXPECT_NE(refusal(filled(fill)).find(message), std::string::npos) << fill << ": " << error;
        EXPECT_TRUE(error.starts_with("item 1 (path): ")) << error;
    }
}

TEST_F(PreviewItemsTest, theAnchorOfAText) {
    const auto size = [](const char* words) {
        std::string problem;
        return *Drawing::textSize(words, XojFont("Sans", 12), 0, problem);
    };
    const auto ab = size("ab");
    const auto text = [&](const std::string& more) {
        return drawing("{{kind = 'text', text = 'ab', x = 500, y = 300, " + more + "}}");
    };
    struct Case {
        const char* anchor;
        double x;
        double y;
    };
    for (const Case c: {Case{"top-left", 0, 0},
                        {"top", 0.5, 0},
                        {"top-right", 1, 0},
                        {"left", 0, 0.5},
                        {"center", 0.5, 0.5},
                        {"right", 1, 0.5},
                        {"bottom-left", 0, 1},
                        {"bottom", 0.5, 1},
                        {"bottom-right", 1, 1}}) {
        // With and without a width which the words are far from reaching
        for (const char* width: {"", ", width = 200"}) {
            SCOPED_TRACE(std::string(c.anchor) + width);
            const auto made = text("anchor = '" + std::string(c.anchor) + "'" + width);
            ASSERT_TRUE(made);
            EXPECT_NEAR(made->bounds().minX + made->bounds().getWidth() / 2, 500 + (0.5 - c.x) * ab.x, 2);
            EXPECT_NEAR(made->bounds().minY + made->bounds().getHeight() / 2, 300 + (0.5 - c.y) * ab.y, 2);
        }
    }
    EXPECT_EQ(refusal("{{kind = 'text', text = 'a', anchor = 'middle'}}").substr(0, 40),
              "item 1 (text): \"anchor\" is \"top-left\", \"");
    EXPECT_EQ(refusal("{{kind = 'text', text = 'a', width = 0}}"),
              "item 1 (text): \"width\" of a text is where its lines break, and above 0");
    EXPECT_EQ(refusal("{{kind = 'text', text = 'a', width = 0/0}}"),
              "item 1 (text): \"width\": must be a finite number");
    EXPECT_EQ(refusal("{{kind = 'text', text = 'a', width = 1e8}}"),
              "item 1 (text): the box needs numbers within +-100000, its width and height not negative");
}

TEST_F(PreviewItemsTest, linesBreakAtTheWidthOfAText) {
    std::string problem;
    const auto one = *Drawing::textSize("word word word", XojFont("Sans", 12), 0, problem);
    const auto wrapped = *Drawing::textSize("word word word", XojFont("Sans", 12), one.x / 2, problem);
    EXPECT_LE(wrapped.x, one.x / 2 + 1);
    EXPECT_GT(wrapped.y, 1.5 * one.y);
    const auto made = drawing("{{kind = 'text', text = 'word word word', width = " + std::to_string(one.x / 2) + "}}");
    ASSERT_TRUE(made);
    EXPECT_GT(made->bounds().getHeight(), 1.5 * one.y);
}

TEST_F(PreviewItemsTest, theRulesOfADrawing) {
    rules.colorByName = [](std::string_view name) {
        return name == "accent" ? std::optional<Color>(Color(0x123456U)) : std::nullopt;
    };
    rules.font = XojFont("Serif", 20);
    rules.ink = Color(0x654321U);
    const auto made = drawing(R"({{kind = "path", points = {0, 0, 1, 1}, color = "accent", fill = "accent"},
                                  {kind = "shape", shape = "ellipse", x = 0, y = 0, width = 2, height = 2,
                                   color = "accent"},
                                  {kind = "text", text = "a"},
                                  {kind = "text", text = "a", color = "accent", font = {name = "Sans", size = 7}}})");
    ASSERT_TRUE(made);
    const auto rgb = [](const std::optional<Color>& c) { return c ? uint32_t{*c} & 0xffffff : 1U; };
    EXPECT_EQ(rgb(made->items()[0].stroke), 0x123456U);
    EXPECT_EQ(rgb(made->items()[0].fill), 0x123456U);
    EXPECT_EQ(rgb(made->items()[1].stroke), 0x123456U);
    EXPECT_EQ(rgb(made->items()[2].fill), 0x654321U);
    EXPECT_EQ(made->items()[2].font.getSize(), 20);
    EXPECT_EQ(rgb(made->items()[3].fill), 0x123456U);
    EXPECT_EQ(made->items()[3].font.getSize(), 7);
    EXPECT_EQ(refusal(R"({{kind = "path", points = {}, color = "no"}})"),
              "item 1 (path): \"color\": there is no color \"no\"");
}

TEST_F(PreviewItemsTest, itemAndGroupIds) {
    const auto made = drawing(R"({
        {kind = "path", points = {0, 0, 10, 0}, id = "line-1"},
        {kind = "shape", shape = "ellipse", x = 0, y = 0, width = 5, height = 5, id = "dot"},
        {kind = "text", text = "hi", x = 0, y = 0, id = "label"},
        {kind = "group", x = 1, y = 2, id = "box-1",
         {kind = "path", points = {0, 0, 10, 10}},
         {kind = "path", points = {1, 1, 2, 2}, id = "inner"},
         {kind = "group", y = 5,
          {kind = "shape", shape = "rectangle", x = 0, y = 0, width = 3, height = 3}},
         {kind = "group", id = "sub-group",
          {kind = "text", text = "sub", x = 0, y = 0}}}})");
    ASSERT_TRUE(made);
    ASSERT_EQ(made->items().size(), 7U);
    EXPECT_EQ(made->items()[0].id, "line-1");
    EXPECT_EQ(made->items()[1].id, "dot");
    EXPECT_EQ(made->items()[2].id, "label");
    EXPECT_EQ(made->items()[3].id, "box-1");
    EXPECT_EQ(made->items()[4].id, "inner");
    EXPECT_EQ(made->items()[5].id, "box-1");
    EXPECT_EQ(made->items()[6].id, "sub-group");

    EXPECT_EQ(refusal(R"({{kind = "path", points = {}, id = ""}})"), "item 1 (path): \"id\" must not be empty");
    EXPECT_EQ(refusal(R"({{kind = "path", points = {}, id = 42}})"), "item 1 (path): \"id\": must be a text");
    EXPECT_EQ(refusal(R"({{kind = "group", id = ""}})"), "item 1 (group): \"id\" must not be empty");
    EXPECT_EQ(refusal("{{kind = 'path', points = {}, id = ('a'):rep(201)}}"),
              "item 1 (path): \"id\" has at most 200 bytes");
    EXPECT_EQ(refusal(R"({{kind = "text", text = "a", id = "\255"}})"), "item 1 (text): \"id\": must be valid UTF-8");
}

/// xournalpp-unit --gtest_also_run_disabled_tests --gtest_filter='*DISABLED_tenThousandPoints'
TEST_F(PreviewItemsTest, DISABLED_tenThousandPoints) {
    rules.limits = Drawing::AREA_LIMITS;
    ASSERT_EQ(luaL_dostring(L, "numbers, tables = {}, {} for i = 1, 10000 do "
                               "local x, y = i % 700, 200 + 100 * math.sin(i / 90) "
                               "numbers[2 * i - 1], numbers[2 * i] = x, y tables[i] = {x = x, y = y} end"),
              LUA_OK);
    for (const char* name: {"numbers", "tables"}) {
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < 20; ++i) {
            ASSERT_TRUE(drawing("{{kind = 'path', points = " + std::string(name) + ", color = 0}}"));
        }
        std::printf("read and make, points as %s: %.2f ms\n", name,
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 20);
    }
}

}  // namespace

#endif
