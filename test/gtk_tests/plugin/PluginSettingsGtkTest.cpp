/*
 * Xournal++
 *
 * xoj.settings: what a plugin can keep, what it cannot, and the event which tells it about changes
 *
 * @license GNU GPLv2 or later
 */

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "control/Control.h"
#include "control/settings/Settings.h"
#include "plugin/PluginSettings.h"

#include "InstalledPluginFixture.h"
#include "LuaApiFixture.h"

#ifdef ENABLE_PLUGINS

namespace {

using Strings = std::vector<std::string>;

class PluginSettingsTest: public LuaApiTest {
protected:
    void SetUp() override {
        LuaApiTest::SetUp();
        // The tests share the settings file of the test run
        control->getSettings()->getCustomElement("pluginSettings").clear();
        destroyMessageDialogs();
        pump();
    }
    void TearDown() override {
        destroyMessageDialogs();
        control->getSettings()->getCustomElement("pluginSettings").clear();
        LuaApiTest::TearDown();
    }

    xoj::plugin::PluginSettings stored(const std::string& id = "test") { return {*control->getSettings(), id}; }
};

TEST_F(PluginSettingsTest, keepsEveryKindOfValue) {
    EXPECT_EQ(run(R"LUA(
        local set, get = xoj.settings.set, xoj.settings.get
        set("text", "h\u{e9} \u{1f600}\n\"\0x")
        set("whole", 3)
        set("big", math.maxinteger)
        set("fraction", 3.0)
        set("small", 0.1)
        set("yes", true)
        set("no", false)
        set("list", {1, "two", {3}})
        set("table", {a = 1, b = {c = false}})
        set("empty", {})
        set("meta", setmetatable({x = 1}, {__index = function() error("not asked") end, __pairs = error}))
        report(get("text") == "h\u{e9} \u{1f600}\n\"\0x")
        report(math.type(get("whole")), get("whole"))
        report(get("big") == math.maxinteger)
        report(math.type(get("fraction")), get("fraction"))
        report(get("small") == 0.1)
        report(get("yes"), get("no"), type(get("no")))
        local list = get("list")
        report(#list, list[1], list[2], list[3][1])
        report(get("table").a, get("table").b.c)
        report(type(get("empty")), next(get("empty")))
        report(get("meta").x, getmetatable(get("meta")))
        report(get("table") ~= get("table"))
        report(get("never"), get("never") == nil))LUA"),
              (Strings{"true", "integer 3", "true", "float 3.0", "true", "true false boolean", "3 1 two 3", "1 false",
                       "table nil", "1 nil", "true", "nil true"}));
}

TEST_F(PluginSettingsTest, refusesWhatItCannotKeep) {
    EXPECT_EQ(run(R"LUA(
        local function refused(value, what)
            local ok, e = pcall(xoj.settings.set, "bad", value)
            report(not ok and e:find(what, 1, true) ~= nil and "ok" or tostring(e))
        end
        refused(print, "a function cannot be stored")
        refused(io.stdout, "a userdata cannot be stored")
        refused(coroutine.create(print), "a thread cannot be stored")
        refused({f = print}, "a function cannot be stored")
        refused(0 / 0, "NaN and infinity")
        refused({1, 1 / 0}, "NaN and infinity")
        local t = {}
        t.self = t
        refused(t, "contains itself")
        refused({1, x = 2}, "both numbers and texts")
        refused({[1] = 1, [3] = 3}, "gaps")
        refused({[0] = 1}, "gaps")
        refused({[1.5] = 1}, "keys of a table")
        refused({[true] = 1}, "keys of a table")
        refused("\255", "not valid UTF-8")
        refused({["\255"] = 1}, "not valid UTF-8")
        refused(string.rep("x", 64 * 1024), "larger than 64 KB")
        local deep = {}
        for i = 1, 32 do deep = {deep} end
        refused(deep, "more than 32 deep")
        -- A table which holds the same tables again and again: 2^30 of them
        local wide = {1}
        for i = 1, 30 do wide = {wide, wide} end
        refused(wide, "larger than 64 KB")
        refused(nil, "xoj.settings.remove")
        report(#xoj.settings.names()))LUA"),
              (Strings{"ok", "ok", "ok", "ok", "ok", "ok", "ok", "ok", "ok", "ok", "ok", "ok", "ok", "ok", "ok", "ok",
                       "ok", "ok", "0"}));
}

TEST_F(PluginSettingsTest, limitsAreReachedExactly) {
    EXPECT_EQ(run(R"LUA(
        local deep = {}
        for i = 1, 31 do deep = {deep} end
        xoj.settings.set("deep", deep)
        local n, t = 0, xoj.settings.get("deep")
        while t do n, t = n + 1, t[1] end
        report(n)
        -- Two quotes belong to the stored text
        xoj.settings.set("long", string.rep("x", 64 * 1024 - 2))
        report(#xoj.settings.get("long"))
        local ok, message = pcall(function() xoj.settings.set("long", string.rep("x", 64 * 1024 - 1)) end)
        -- The message names the file and the line of the script
        report(ok, message:match("main%.lua:%d+: (.*)")))LUA"),
              (Strings{"32", "65534",
                       "false The setting \"long\" cannot be stored: all settings of a plugin together may take 1 MB, "
                       "and one value 64 KB"}));
}

TEST_F(PluginSettingsTest, namesAndRemoveAndBadNames) {
    EXPECT_EQ(run(R"LUA(
        xoj.settings.set("b", 1)
        xoj.settings.set("a b\tc", 2)
        report(table.concat(xoj.settings.names(), ";"))
        report(xoj.settings.remove("b"), xoj.settings.remove("b"), xoj.settings.get("b"))
        for _, name in ipairs{"", string.rep("n", 129), "\1", "a\0b"} do
            for _, f in ipairs{"get", "set", "remove"} do
                assert(not pcall(xoj.settings[f], name, 1), f)
            end
        end
        assert(not pcall(xoj.settings.get))
        report("done"))LUA"),
              (Strings{"a b\tc;b", "true false nil", "done"}));
}

TEST_F(PluginSettingsTest, aPluginSeesItsOwnSettingsOnly) {
    load("xoj.settings.set('x', 1)");
    auto& other =
            load("report(xoj.settings.get('x'), #xoj.settings.names()) xoj.settings.set('x', 2)", "id=other.plugin\n");
    EXPECT_EQ(other.output(), Strings{"nil 0"});
    EXPECT_EQ(stored().get("x"), "1");
    EXPECT_EQ(stored("other.plugin").get("x"), "2");

    plugins.clear();
    EXPECT_EQ(stored().get("x"), "1") << "they stay when the plugin is gone";
    EXPECT_EQ(run("report(xoj.settings.get('x'))"), Strings{"1"});
}

TEST_F(PluginSettingsTest, aBrokenTextGivesNilAndIsKeptUntilSet) {
    stored().set("broken", "{not json");
    stored().set("good", "[1]");
    EXPECT_EQ(run(R"LUA(
        local value, why = xoj.settings.get("broken")
        report(value, why:find("is broken") ~= nil)
        report(xoj.settings.get("good")[1], table.concat(xoj.settings.names(), ";")))LUA"),
              (Strings{"nil true", "1 broken;good"}));
    EXPECT_EQ(stored().get("broken"), "{not json");
    EXPECT_EQ(run("xoj.settings.set('broken', 5) report(xoj.settings.get('broken'))"), Strings{"5"});
}

TEST_F(PluginSettingsTest, theEventComesLaterWithTheNames) {
    auto& p = load(R"LUA(
        xoj.events.on("settingsChanged", function(c)
            report('[' .. c.origin .. ']', table.concat(c.names, ";"))
        end)
        function change()
            xoj.settings.set("b", 1)
            xoj.settings.set("a", 1)
            xoj.settings.set("a", 2)
            report("returning")
        end
        function same() xoj.settings.set("a", 2) xoj.settings.remove("never") end
        function drop() xoj.settings.remove("b") end)LUA");
    pump();
    EXPECT_TRUE(p.output().empty());
    p.call("change");
    EXPECT_EQ(p.output(), Strings{"returning"}) << "not inside the call";
    pump();
    EXPECT_EQ(p.output().back(), "[test] a;b");
    p.call("same");
    pump();
    EXPECT_EQ(p.output().size(), 2U) << "nothing changed";
    p.call("drop");
    pump();
    EXPECT_EQ(p.output().back(), "[test] b");
}

TEST_F(PluginSettingsTest, anotherPluginIsNotTold) {
    auto& watcher = load("xoj.events.on('settingsChanged', function() report('told') end)", "id=watcher\n");
    load("xoj.settings.set('x', 1)");
    pump();
    EXPECT_TRUE(watcher.output().empty());
}

TEST_F(PluginSettingsTest, eachIsToldItsOwnWhenTwoChangeThingsAtOnce) {
    const std::string script = R"LUA(
        xoj.events.on("settingsChanged", function(c) report('[' .. c.origin .. ']', table.concat(c.names, ";")) end)
        function change() xoj.settings.set(name, 1) end)LUA";
    auto& one = load("name = 'a'" + script, "id=one\n");
    auto& two = load("name = 'b'" + script, "id=two\n");
    one.call("change");
    two.call("change");
    pump();
    EXPECT_EQ(one.output(), Strings{"[one] a"});
    EXPECT_EQ(two.output(), Strings{"[two] b"});
}

TEST_F(PluginSettingsTest, aHandlerWhichSetsAgainIsStoppedAfterEightRounds) {
    auto& p = load(R"LUA(
        local n = 0
        xoj.events.on("settingsChanged", function()
            n = n + 1
            report(n)
            xoj.settings.set("x", n)
        end)
        function start() xoj.settings.set("x", 0) end)LUA");
    p.call("start");
    pump();
    EXPECT_EQ(p.output().size(), 8U);
    EXPECT_EQ(messageDialogs().size(), 1U) << "the user is told";
}

TEST_F(PluginSettingsTest, aHandlerWhichSetsTheSameValueIsNotHeardAgain) {
    auto& p = load(R"LUA(
        xoj.events.on("settingsChanged", function()
            report("told")
            xoj.settings.set("x", 1)
        end)
        function start() xoj.settings.set("x", 0) end)LUA");
    p.call("start");
    pump();
    EXPECT_EQ(p.output(), (Strings{"told", "told"}));
    EXPECT_TRUE(messageDialogs().empty());
}

}  // namespace

#endif
