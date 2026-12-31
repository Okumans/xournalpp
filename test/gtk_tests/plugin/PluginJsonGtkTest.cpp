/*
 * Xournal++
 *
 * xoj.json: what a script writes and reads, also what comes from a program which means harm
 *
 * @license GNU GPLv2 or later
 */

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "InstalledPluginFixture.h"
#include "LuaApiFixture.h"

#ifdef ENABLE_PLUGINS

namespace {

using Strings = std::vector<std::string>;

class PluginJsonTest: public LuaApiTest {
protected:
    void SetUp() override {
        LuaApiTest::SetUp();
        destroyMessageDialogs();
        pump();
    }
    void TearDown() override {
        destroyMessageDialogs();
        LuaApiTest::TearDown();
    }
};

TEST_F(PluginJsonTest, aValueIsWrittenAsOneLine) {
    EXPECT_EQ(run(R"LUA(
        local e = xoj.json.encode
        report(e{ b = { 1, 2.5, true, false }, a = 'two\nlines\r\0' })
        report(e(7), e(7.0), e(7 / 1), e(-0.5), e('ก'), e(true))
        report(e{}, e(xoj.json.list{}), e(xoj.json.list()), e{ x = xoj.json.list{} })
        report(e(xoj.json.NULL), e{ 1, xoj.json.NULL, 3 }, e{ a = xoj.json.NULL })
        report(e(math.maxinteger), e(math.mininteger)))LUA"),
              (Strings{R"({"a":"two\u000alines\u000d\u0000","b":[1,2.5,true,false]})", "7 7.0 7.0 -0.5 \"ก\" true",
                       "{} [] [] {\"x\":[]}", "null [1,null,3] {\"a\":null}",
                       "9223372036854775807 -9223372036854775808"}));
}

TEST_F(PluginJsonTest, whatJsonCannotSayIsAnError) {
    const Strings out = run(R"LUA(
        local function problem(v)
            local ok, e = pcall(xoj.json.encode, v)
            report(ok, (tostring(e):gsub('^.-:%d+: ', '')))
        end
        local loop = {} loop.self = loop
        local deep = 1 for _ = 1, 129 do deep = { deep } end
        local large = ('x'):rep(1024 * 1024)
        local many = {} for i = 1, 40 do many[i] = large end
        local named = xoj.json.list{} named.a = 1
        problem(print)
        problem(0 / 0)
        problem(1 / 0)
        problem('\255')
        problem({ ['\255'] = 1 })
        problem({ 1, nil, 3 })
        problem({ 1, a = 2 })
        problem({ [1.5] = 1 })
        problem(loop)
        problem(deep)
        problem(many)
        problem(named)
        problem(xoj.document.currentPage())
        -- Escapes make it six times as long as what it holds
        problem(('\1'):rep(8 * 1024 * 1024))
        report(pcall(xoj.json.encode))
        report(pcall(xoj.json.list, setmetatable({}, {}))))LUA");
    ASSERT_EQ(out.size(), 16U);
    for (size_t i = 0; i < 14; ++i) {
        EXPECT_TRUE(out[i].starts_with("false xoj.json.encode: ")) << i << " " << out[i];
    }
    EXPECT_NE(out[0].find("a function cannot be written as JSON"), std::string::npos) << out[0];
    EXPECT_NE(out[5].find("gaps"), std::string::npos) << out[5];
    EXPECT_NE(out[10].find("larger than 32768 KB"), std::string::npos) << out[10];
    EXPECT_NE(out[11].find("xoj.json.list()"), std::string::npos) << out[11];
    EXPECT_NE(out[13].find("larger than 32768 KB"), std::string::npos) << out[13];
    EXPECT_TRUE(out[14].starts_with("false ")) << out[14];
    EXPECT_NE(out[15].find("metatable"), std::string::npos) << out[15];
}

TEST_F(PluginJsonTest, aTextIsReadAndNothingLosesItsPlace) {
    EXPECT_EQ(run(R"LUA(
        local d, e, NULL = xoj.json.decode, xoj.json.encode, xoj.json.NULL
        local v = d(' {"a":[null,1,null],"b":null,"c":{},"d":[],"e":"\\u0e01\\ud83d\\ude00"} ')
        report(#v.a, v.a[1] == NULL, v.a[2], v.a[3] == NULL, v.b, v.e)
        report(e(v))  -- what is read is written as it was, but for a null in an object
        report(d('null') == NULL, d('false'), d('"x"'))
        local n = d('[9223372036854775807,9223372036854775808,-9223372036854775809,1e2,1.0,1,-0,12345678901234567890123]')
        for i = 1, #n do n[i] = math.type(n[i]) end
        report(table.unpack(n)))LUA"),
              (Strings{"3 true 1 true nil ก😀", "{\"a\":[null,1,null],\"c\":{},\"d\":[],\"e\":\"ก😀\"}", "true false x",
                       "integer float float float float integer integer float"}));
}

TEST_F(PluginJsonTest, whatIsWrongWithATextIsToldAndIsNoError) {
    const Strings out = run(R"LUA(
        local function read(text)
            local v, problem = xoj.json.decode(text)
            report(v == nil, problem)
        end
        read('')
        read('{"a":1,}')
        read('[1] 2')
        read('NaN')
        read('-Infinity')
        read('1e999')
        read('{"a":1,"a":2}')
        read('"\255"')
        read('"a\nb"')
        read('"\\uzz00"')
        read(('['):rep(129) .. (']'):rep(129))
        read('[' .. ('0,'):rep(1000000) .. '0]')
        read('"' .. ('x'):rep(32 * 1024 * 1024) .. '"')
        report(#xoj.json.decode('[' .. ('0,'):rep(999998) .. '0]'))
        report(xoj.json.decode(('['):rep(128) .. (']'):rep(128)) ~= nil)
        report(pcall(xoj.json.decode, nil))
        -- Whatever the bytes are, a value or a problem comes back
        math.randomseed(1)
        local pieces = { '{', '}', '[', ']', ',', ':', '"', '\\', 'u', '1', '.', 'e', '-', 'n', 'true', ' ', '\0', '\200' }
        local good = 0
        for _ = 1, 5000 do
            local t = {} for i = 1, math.random(1, 30) do t[i] = pieces[math.random(#pieces)] end
            local ok, v, problem = pcall(xoj.json.decode, table.concat(t))
            if ok and (v ~= nil or type(problem) == 'string') then good = good + 1 end
        end
        report(good))LUA");
    ASSERT_EQ(out.size(), 17U);
    for (size_t i = 0; i < 13; ++i) {
        EXPECT_TRUE(out[i].starts_with("true ")) << i << " " << out[i];
    }
    EXPECT_EQ(out[2], "true something follows the value at byte 5");
    EXPECT_NE(out[11].find("too many values"), std::string::npos) << out[11];
    EXPECT_EQ(out[12], "true the text is larger than 32768 KB");
    EXPECT_EQ(out[13], "999999");
    EXPECT_EQ(out[14], "true");
    EXPECT_TRUE(out[15].starts_with("false ")) << out[15];
    EXPECT_EQ(out[16], "5000");
}

TEST_F(PluginJsonTest, whatIsWrittenIsReadAsItWas) {
    EXPECT_EQ(run(R"LUA(
        math.randomseed(2)
        local function value(depth)
            local kind = math.random(depth < 4 and 9 or 7)
            if kind == 1 then  -- all 64 bits; Lua 5.3 has no random number of this range
                return (math.random(0, 0x7fffffff) << 33) ~ (math.random(0, 0x7fffffff) << 2) ~ math.random(0, 3)
            elseif kind == 2 then return math.random() * 10 ^ math.random(-30, 30)
            elseif kind == 3 then return math.random(2) == 1
            elseif kind == 4 then return xoj.json.NULL
            elseif kind <= 7 then
                local t = {} for i = 1, math.random(0, 8) do t[i] = utf8.char(math.random(0, 0xD7FF)) end
                return table.concat(t)
            elseif kind == 8 then
                local t = xoj.json.list{} for i = 1, math.random(0, 4) do t[i] = value(depth + 1) end
                return t
            end
            local t = {}
            for _ = 1, math.random(0, 4) do
                local v = value(depth + 1)
                if v ~= xoj.json.NULL then t['k' .. math.random(100)] = v end
            end
            return t
        end
        local wrong = 0
        for _ = 1, 3000 do
            local text = xoj.json.encode(value(0))
            local again = xoj.json.encode((xoj.json.decode(text)))
            if again ~= text or text:find('[\r\n]') then wrong = wrong + 1 end
        end
        report(wrong))LUA"),
              Strings{"0"});
}

TEST_F(PluginJsonTest, whatIsWrittenCanBeReadAlsoAtTheLimits) {
    EXPECT_EQ(run(R"LUA(
        local function both(v)
            local ok, text = pcall(xoj.json.encode, v)
            if not ok then return 'not written' end
            return xoj.json.decode(text) == nil and 'not read' or 'both'
        end
        local many = {} for i = 1, 999999 do many[i] = 1 end  -- and the list itself
        report(both(many))
        many[1000000] = 1
        report(both(many))
        local shared = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1}
        for _ = 1, 6 do local t = {} for i = 1, 10 do t[i] = shared end shared = t end
        report(both(shared))  -- few tables, ten million values
        local deep = 1 for _ = 1, 128 do deep = { a = deep } end
        report(both(deep), both({ deep }))
        deep = xoj.json.list{} for _ = 1, 127 do deep = xoj.json.list{ deep } end
        report(both(deep), both({ deep })))LUA"),
              (Strings{"both", "not written", "not written", "both not written", "both not written"}));
}

TEST_F(PluginJsonTest, aTextWhichWasCutInsideOfACharacterIsStillRead) {
    EXPECT_EQ(run(R"LUA(
        report(xoj.json.decode('"Good \\ud83d"') == 'Good \u{FFFD}', xoj.json.decode('"\\ude00 morning"') == '\u{FFFD} morning')
        report(xoj.json.decode('"\\udc00"') == '\u{FFFD}'))LUA"),
              (Strings{"true true", "true"}));
}

}  // namespace

#endif
