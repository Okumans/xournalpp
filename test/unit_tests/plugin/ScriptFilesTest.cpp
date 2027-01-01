/*
 * Xournal++
 *
 * The files of a job of a plugin's script, with a bare Lua state and a real folder
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>

#include <glib.h>
#include <gtest/gtest.h>

#include "model/PictureDecoding.h"
#include "plugin/ScriptClock.h"
#include "plugin/ScriptFiles.h"
#include "plugin/ScriptJob.h"
#include "plugin/ScriptMemory.h"
#include "plugin/api/Tables.h"
#include "util/LeavableThread.h"
#include "util/PathUtil.h"

#include "FolderLinks.h"
#include "SystemCalls.h"
#include "TempDir.h"

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}

namespace {

using xoj::plugin::ScriptFiles;
using xoj::plugin::ScriptJob;
using xoj::plugin::ScriptMemory;
using xoj::test::makeLink;
using End = ScriptJob::End;

constexpr const char* SECRET = "a secret of the user";

void put(const fs::path& file, const std::string& text) { std::ofstream(file, std::ios::binary) << text; }
std::string get(const fs::path& file) {
    std::ifstream stream(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), {}};
}

class ScriptFilesTest: public ::testing::Test {
public:  // The functions of the script use it
    static inline ScriptFilesTest* self = nullptr;

    void SetUp() override {
        self = this;
        fs::create_directory(outside);
        put(outside / "secret.txt", SECRET);
        L = luaL_newstate();
        memory.install(L);
        clock.install(L);
        luaL_openlibs(L);
        ScriptFiles::open(L);
        add("file", [](lua_State* L) { return self->files->pushFile(L, 1); });
        add("files", [](lua_State* L) {
            lua_settop(L, 1);
            return self->files->pushFiles(L, 1);
        });
        add("source", [](lua_State* L) {
            self->files->pushSource(L, self->outside / "secret.txt", "chosen.md");
            return 1;
        });
        // As before a program starts
        add("flush", [](lua_State* L) { return self->files->flush(L, "flush", [](lua_State*) { return 0; }); });
        // Something which happens outside of the script
        add("happen", [](lua_State*) {
            self->happen();
            return 0;
        });
        add("picture", [](lua_State* L) {
            auto* image = new (lua_newuserdata(L, sizeof(xoj::plugin::api::ScriptImage))) xoj::plugin::api::ScriptImage;
            image->bytes = std::make_shared<const std::string>("the bytes of a picture");
            luaL_setmetatable(L, "xoj.Image");
            return 1;
        });
        luaL_newmetatable(L, "xoj.Image");
        lua_pushcfunction(L, [](lua_State* L) {
            static_cast<xoj::plugin::api::ScriptImage*>(lua_touserdata(L, 1))->~ScriptImage();
            return 0;
        });
        lua_setfield(L, -2, "__gc");
        lua_pop(L, 1);
        makeFiles({});
    }
    void TearDown() override {
        job.reset();
        files.reset();
        lua_close(L);
        EXPECT_EQ(get(outside / "secret.txt"), SECRET);
        EXPECT_EQ(std::distance(fs::directory_iterator(outside), {}), 1);
        xoj::util::LeavableThread::joinLeft();
        EXPECT_TRUE(fs::is_empty(parent));
        self = nullptr;
    }
    void makeFiles(ScriptFiles::Limits limits) {
        std::string error;
        files = ScriptFiles::create(parent, limits, error);
        ASSERT_TRUE(files) << error;
    }
    void add(const char* name, lua_CFunction function) {
        lua_pushcfunction(L, function);
        lua_pushcclosure(
                L, [](lua_State* L) { return ScriptJob::call(L, lua_tocfunction(L, lua_upvalueindex(1))); }, 1);
        lua_setglobal(L, name);
    }

    void start(const std::string& code) {
        ended.reset();
        ScriptJob::Host host;
        host.run = [this](const std::function<void()>& piece) {
            clock.enter();
            piece();
            clock.leave();
        };
        host.schedule = [this]() { asked = true; };
        host.over = [this](End how, const std::string& text) {
            ended = how;
            message = text;
        };
        job = std::make_unique<ScriptJob>(
                L, clock, memory, ScriptJob::Limits{},
                [code = "local function run() " + code + "\nend\nresult = table.concat({ run() }, '|')"](lua_State* L) {
                    if (luaL_loadbuffer(L, code.data(), code.size(), "=script") != LUA_OK) {
                        throw std::runtime_error(lua_tostring(L, -1));
                    }
                    return 0;
                },
                std::move(host));
    }
    /// Until the job has ended, or waits if `untilItWaits`. The thread tells the main loop when something is done
    void drive(bool untilItWaits = false) {
        while (!ended) {
            if (std::exchange(asked, false)) {
                job->step();
            } else if (untilItWaits) {
                return;
            } else {
                g_main_context_iteration(nullptr, true);
            }
        }
    }
    std::string outcome() {
        switch (ended.value()) {
            case End::DONE: {
                lua_getglobal(L, "result");
                size_t length = 0;
                const char* text = luaL_tolstring(L, -1, &length);
                std::string result(text, length);
                lua_settop(L, 0);
                return result;
            }
            case End::FAILED:
                return "failed: " + message;
            case End::CANCELLED:
                return "cancelled";
            default:
                return "a limit: " + message;
        }
    }
    std::string run(const std::string& code) {
        start(code);
        drive();
        return outcome();
    }
    /// A call of the script which is no job, where nothing can wait
    std::string call(const std::string& code) {
        clock.enter();
        if (luaL_loadstring(L, code.c_str()) == LUA_OK) {
            lua_pcall(L, 0, 1, 0);
        }
        clock.leave();
        std::string result = luaL_tolstring(L, -1, nullptr);
        lua_settop(L, 0);
        return result;
    }
    fs::path inside(const char* name) const { return files->getFolder() / name; }

    xoj::test::TempDir temp;
    const fs::path outside = temp / "outside";
    const fs::path parent = temp / "jobs";
    ScriptMemory memory;
    ScriptClock clock;
    lua_State* L = nullptr;
    std::shared_ptr<ScriptFiles> files;
    std::unique_ptr<ScriptJob> job;
    std::function<void()> happen;
    std::optional<End> ended;
    std::string message;
    bool asked = false;
};

// What a file can do

TEST_F(ScriptFilesTest, aFileIsWrittenAndRead) {
    EXPECT_EQ(run(R"LUA(
        local f = file('a b.txt')
        local before = f.size
        f:write('one ') f:write('') f:write('two\0')
        return tostring(before), f.size, f:read(), f:read() == f:read() and 'the same', f.name)LUA"),
              std::string("nil|8|one two\0|the same|a b.txt", 31));
    EXPECT_EQ(run("return file('a b.txt').path"), Util::toGFilename(inside("a b.txt")).c_str());
    EXPECT_EQ(run("return file('a b.txt').uri"), Util::toUri(inside("a b.txt")));
}

TEST_F(ScriptFilesTest, anEmptyFileIsNoMissingFile) {
    EXPECT_EQ(run(R"LUA(
        file('empty'):write('')
        local none, problem = file('none'):read()
        return file('empty').size, '[' .. file('empty'):read() .. ']', tostring(file('empty'):read(1)),
               tostring(none), problem, select(2, file('none'):read(1)))LUA"),
              "0|[]|nil|nil|There is no file \"none\".|There is no file \"none\".");
}

TEST_F(ScriptFilesTest, aFileIsReadInPieces) {
    EXPECT_EQ(run(R"LUA(
        file('a'):write('0123456789')
        local f, all = file('a'), {}
        for piece in function() return f:read(4) end do all[#all + 1] = piece end
        file('a'):write('abc')
        all[#all + 1] = f:read(2)
        all[#all + 1] = file('a'):read(1)
        return table.unpack(all))LUA"),
              "0123|4567|89|ab|0");
}

/// More than is read ahead. Only the one which was read last keeps that
TEST_F(ScriptFilesTest, manyLargeFilesAreReadInTurns) {
    EXPECT_EQ(run(R"LUA(
        local block, all = ('0123456789abcdef'):rep(65536 // 16 + 1), {}
        for i = 1, 12 do
            for _ = 1, 20 do file('f' .. i):write(i .. block) end
            all[i] = { file = file('f' .. i), got = {} }
        end
        for _ = 1, 30 do
            for _, one in ipairs(all) do one.got[#one.got + 1] = one.file:read(50001) end
        end
        for i, one in ipairs(all) do
            if table.concat(one.got) ~= (i .. block):rep(20) then return 'wrong', i end
            if one.file:read(1) then return 'more', i end
        end
        return 'right')LUA"),
              "right");
}

TEST_F(ScriptFilesTest, aPictureAndAFileAreData) {
    EXPECT_EQ(run(R"LUA(
        local f = file('a')
        f:write('<') f:write(picture()) f:write(source()) f:write('>')
        file('b/c'):write(f)
        f:write(f)
        return file('b/c'):read(), f.size)LUA"),
              "<the bytes of a picturea secret of the user>|88");
}

TEST_F(ScriptFilesTest, whatIsNoDataIsAnError) {
    EXPECT_EQ(run("return select(2, pcall(function() file('a'):write(5) end))"),
              "script:1: file:write takes a text, a picture or a file");
    EXPECT_EQ(run("return select(2, pcall(function() file('a'):read(0) end))"),
              "script:1: file:read: the number of bytes is from 1 to 268435456");
    // As the functions of Lua take them. They must not be lost without a word
    EXPECT_EQ(run("return select(2, pcall(function() file('a'):write('b', 'c') end))"),
              "script:1: file:write takes one value");
    EXPECT_EQ(run("return select(2, pcall(function() file('a'):read(1, 2) end))"),
              "script:1: file:read takes one number, or nothing");
    EXPECT_EQ(run("return tostring(file('a').size), select(2, pcall(function() return file('a').siz end)), "
                  "select(2, pcall(function() return file('a')[1] end))"),
              "nil|script:1: a file has no \"siz\"|script:1: a file has no \"number\"");
}

/// With it the script could call __gc, and use the file afterwards
TEST_F(ScriptFilesTest, theScriptDoesNotGetTheMetatable) {
    EXPECT_EQ(run("return getmetatable(file('a')), tostring(pcall(setmetatable, file('a'), {}))"), "xoj.File|false");
}

TEST_F(ScriptFilesTest, theSourceCanOnlyBeRead) {
    EXPECT_EQ(run("return source().name, source():read(), source().size, source():read(8)"),
              "chosen.md|a secret of the user|20|a secret");
    EXPECT_EQ(run("return source().path"), Util::toGFilename(outside / "secret.txt").c_str());
    EXPECT_EQ(run("source():write('x')"), "failed: script:1: file:write: the source cannot be changed");
}

TEST_F(ScriptFilesTest, theFilesAreListed) {
    EXPECT_EQ(run(R"LUA(
        for _, name in ipairs{ 'b.pdf', 'a/c.pdf', 'a.txt' } do file(name):write(name) end
        local function names(pattern)
            local all = {}
            for i, f in ipairs(files(pattern)) do all[i] = f.name .. '=' .. f:read() end
            return table.concat(all, ' ')
        end
        return names(), names('%.pdf$'), names('none'), select(2, pcall(files, '%')))LUA"),
              "a.txt=a.txt a/c.pdf=a/c.pdf b.pdf=b.pdf|a/c.pdf=a/c.pdf b.pdf=b.pdf||"
              "files: malformed pattern (ends with '%')");
    EXPECT_EQ(run("for i = 1, 1001 do file('many/' .. i):write('') end return #files('^many/')"), "1001");
}

/// Otherwise nothing of it would be there for a program
TEST_F(ScriptFilesTest, textsAreOnTheDiskAfterAFlush) {
    happen = [this]() { message = get(inside("a")); };
    EXPECT_EQ(run("file('a'):write('x') happen()"), "");
    EXPECT_EQ(message, "");
    EXPECT_EQ(run("file('a'):write('y') flush() happen()"), "");
    EXPECT_EQ(get(inside("a")), "xy");
}

// Nothing outside

TEST_F(ScriptFilesTest, aNameOutsideIsAnError) {
    for (const std::string name:
         {"../x", "a/../../x", "a/..", "/etc/passwd", "C:/x", "C:\\\\x", "..\\\\x", "\\\\x", "a\\\\..\\\\x"}) {
        const std::string result = run("file('" + name + "')");
        EXPECT_TRUE(result.ends_with("\" is outside of the folder of the job")) << name << ": " << result;
    }
    for (const std::string name:
         {"a:b.png", "C:x", "a?", "nul", "media/CON.txt", "com1", "a.", "a /b", "a\\\\b", "a\\0b", "\\xff"}) {
        const std::string result = run("file('" + name + "')");
        EXPECT_TRUE(result.ends_with("\" is no name on Windows")) << name << ": " << result;
    }
    for (const std::string name: {"", ".", "a/", "./"}) {
        const std::string result = run("file('" + name + "')");
        EXPECT_TRUE(result.ends_with("\" is no name of a file")) << name << ": " << result;
    }
    EXPECT_EQ(run("file(('a'):rep(201))"), "failed: script:1: file: a name has at most 200 bytes");
    EXPECT_EQ(run("return file('./a//b.png').name"), "a/b.png");
}

TEST_F(ScriptFilesTest, aLinkLeadsNowhere) {
    if (!makeLink(outside / "secret.txt", inside("evil.md")) || !makeLink(outside, inside("media"))) {
        GTEST_SKIP() << "links cannot be made here";
    }
    EXPECT_EQ(
            run(R"LUA(
        local f = file('evil.md')
        return #files(), tostring(f.size), select(2, f:read()), select(2, f:read(1)),
               select(2, file('media/secret.txt'):read()))LUA"),
            "0|nil|There is no file \"evil.md\".|There is no file \"evil.md\".|There is no file \"media/secret.txt\".");
    EXPECT_EQ(run("file('copy'):write(file('evil.md'))"), "failed: There is no file \"evil.md\".");
    for (const std::string name: {"evil.md", "media/secret.txt", "media/new.txt"}) {
        const std::string result = run("pcall(function() file('" + name + "'):write('x') flush() end) return 'on'");
        EXPECT_TRUE(result.starts_with("failed: \"" + name + "\" cannot be written")) << result;
    }
}

/// The name was fine when it was asked about, and the file as well when it was read first
TEST_F(ScriptFilesTest, aLinkWhichTakesThePlaceOfAFileLeadsNowhere) {
    bool made = true;
    happen = [&]() {
        fs::remove(inside("a"));
        made = makeLink(outside / "secret.txt", inside("a"));
    };
    const std::string result =
            run("local f = file('a') f:write('mine') local was = f:read(1) happen() return was, tostring(f:read())");
    if (!made) {
        GTEST_SKIP() << "links cannot be made here";
    }
    EXPECT_EQ(result, "m|nil");
    EXPECT_EQ(run("return select(2, file('a'):read())"), "There is no file \"a\".");
}

TEST_F(ScriptFilesTest, twoNamesWhichAreOneOnWindowsAreAnErrorEverywhere) {
    EXPECT_EQ(run("file('a.png'):write('x') file('A.png'):write('y')"),
              "failed: script:1: file:write: \"A.png\" and \"a.png\" are the same on Windows or macOS");
    EXPECT_EQ(run("file('Media/b'):write('x') file('media/c'):write('y')"),
              "failed: script:1: file:write: \"media\" and \"Media\" are the same on Windows or macOS");
    // One letter, and a letter with an accent
    EXPECT_EQ(run("file('caf\u00e9'):write('x') file('cafe\u0301'):write('y')"),
              "failed: script:1: file:write: \"cafe\u0301\" and \"caf\u00e9\" are the same on Windows or macOS");
    EXPECT_EQ(run("file('Media/c'):write('x') return file('Media/c'):read()"), "x");
}

// Waiting

/// The window goes on while a file is read: the job has given the turn back, and not stood still
TEST_F(ScriptFilesTest, theJobWaitsForTheDisk) {
    for (const std::string code: {"file('a'):read()", "file('a'):read(1)", "return file('a').size", "files()",
                                  "flush()", "file('a'):write(file('b'))", "file('a'):write(('x'):rep(2^20))"}) {
        files.reset();
        makeFiles({});
        put(inside("b"), "b");
        start(code);
        drive(true);
        EXPECT_FALSE(ended) << code;
        drive();
        EXPECT_EQ(ended, End::DONE) << code << ": " << message;
    }
}

TEST_F(ScriptFilesTest, writingWorksWhereNothingCanWait) {
    makeFiles({.buffer = 100});
    EXPECT_EQ(run(R"LUA(
        local f = file('a')
        local text = ('word '):rep(200)
        text:gsub('%a+', function(w) f:write(w) end)
        local t = { 3, 1, 2 }
        table.sort(t, function(a, b) f:write('.') return a < b end)
        coroutine.wrap(function() f:write(('x'):rep(1000)) end)()
        local written = f:read():gsub('%.', '')
        return written == ('word'):rep(200) .. ('x'):rep(1000) and 'right')LUA"),
              "right");
    EXPECT_EQ(run("('a'):gsub('a', function() file('a'):write(file('b')) end)"),
              "failed: script:1: file:write with a file waits and cannot be used inside of a coroutine, onLine, or a "
              "function which string.gsub or table.sort calls");
    EXPECT_EQ(call("return select(2, pcall(function() file('a'):read() end))"),
              "[string \"return select(2, pcall(function() file('a'):r...\"]:1: file:read waits, and only a job can do "
              "that");
}

TEST_F(ScriptFilesTest, aLargeTextIsWrittenInParts) {
    makeFiles({.buffer = 1000});
    EXPECT_EQ(run(R"LUA(
        local text = ('0123456789abc'):rep(1000)
        file('a'):write('<') file('b'):write('b') file('a'):write(text) file('a'):write('>')
        return file('a'):read() == '<' .. text .. '>' and 'right', file('b'):read())LUA"),
              "right|b");
}

/// A name needs memory as well, which no limit of the script counts
TEST_F(ScriptFilesTest, manyEmptyTextsDoNotWaitForEver) {
    makeFiles({.buffer = 10000});
    size_t there = 0;
    happen = [&]() { there = static_cast<size_t>(std::distance(fs::directory_iterator(files->getFolder()), {})); };
    EXPECT_EQ(run("for i = 1, 1000 do file('name' .. i):write('') end happen() return #files()"), "1000");
    EXPECT_GT(there, 800U);
}

// What cannot go on

TEST_F(ScriptFilesTest, aFullDiskEndsTheJob) {
    constexpr const char* FULL = "failed: There is no space left on the disk for the files of the plugin.";
    makeFiles({.buffer = 100, .disk = 250});
    EXPECT_EQ(run("for i = 1, 100 do pcall(function() file('a'):write(('x'):rep(99)) end) end return 'on'"), FULL);
    EXPECT_EQ(fs::file_size(inside("a")), 198U);
    makeFiles({.buffer = 100, .disk = 250});
    EXPECT_EQ(run("('x'):rep(9):gsub('x', function() pcall(function() file('a'):write(('x'):rep(99)) end) end)"), FULL);
    put(temp / "large", std::string(1000, 'x'));
    fs::rename(temp / "large", inside("large"));
    EXPECT_EQ(run("pcall(function() file('b'):write(file('large')) end) return 'on'"), FULL);
}

TEST_F(ScriptFilesTest, aFileWhichIsTooLargeIsReadInPiecesOnly) {
    makeFiles({.readAtOnce = size_t{2} << 20});
    EXPECT_EQ(run("file('a'):write(('x'):rep(2 * 2^20)) return #file('a'):read()"), "2097152");
    EXPECT_EQ(run("file('a'):write('x') pcall(function() file('a'):read() end) return 'on'"),
              "failed: \"a\" is too large for the plugin: it can read 2 MiB at once.");
    EXPECT_EQ(run("local f, n = file('a'), 0 for p in function() return f:read(2^20) end do n = n + #p end return n"),
              "2097153");
}

TEST_F(ScriptFilesTest, aFileWhichChangesWhileItIsReadIsAProblem) {
    // Larger than what is read ahead
    const std::string large(3 << 20, 'x');
    put(inside("a"), large);
    constexpr const char* CODE = R"LUA(
        local f = file('a')
        local first = #f:read(2^20)
        happen()
        local none, problem = f:read(2^21)
        return first, tostring(none), problem, f:read(1))LUA";
    constexpr const char* CHANGED = "1048576|nil|\"a\" was changed while it was read.|";
    happen = [this]() { std::ofstream(inside("a"), std::ios::app) << "more"; };
    EXPECT_EQ(run(CODE), std::string(CHANGED) + "x");
    happen = [this]() { put(inside("a"), "short"); };
    EXPECT_EQ(run(CODE), std::string(CHANGED) + "s");
    // Another file of the same size
    put(inside("a"), large);
    happen = [&]() {
        put(inside("b"), std::string(large.size(), 'y'));
        fs::rename(inside("b"), inside("a"));
    };
    EXPECT_EQ(run(CODE), std::string(CHANGED) + "y");
}

/// Half of it may be old and half of it new
TEST_F(ScriptFilesTest, aFileIntoWhichSomebodyWritesAllTheTimeIsAProblem) {
    put(inside("a"), std::string(20 << 20, 'x'));
    std::atomic<bool> stop = false;
    std::atomic<bool> begun = false;
    std::thread other([&]() {
        std::ofstream stream(inside("a"), std::ios::binary | std::ios::app);
        while (!stop) {
            stream << 'y' << std::flush;
            begun = true;
        }
    });
    while (!begun) {
        std::this_thread::yield();
    }
    EXPECT_EQ(run("return select(2, file('a'):read())"), "\"a\" was changed while it was read.");
    stop = true;
    other.join();
}

// The end

TEST_F(ScriptFilesTest, theFolderGoesHoweverTheJobEnds) {
    for (const std::string code: {"kept = file('a') kept:write('x') flush()", "kept = file('a') flush() error('x')",
                                  "kept = file('a') kept:write('x') flush() while true do end"}) {
        files.reset();
        makeFiles({});
        const fs::path folder = files->getFolder();
        EXPECT_TRUE(fs::exists(folder));
        start(code);
        if (code.find("while") == std::string::npos) {
            drive();
        } else {
            for (int i = 0; i < 20; ++i) {
                g_main_context_iteration(nullptr, false);
                if (std::exchange(asked, false)) {
                    job->step();
                }
            }
            job->cancel();
            EXPECT_EQ(ended, End::CANCELLED);
        }
        files.reset();
        xoj::util::LeavableThread::joinLeft();
        EXPECT_FALSE(fs::exists(folder)) << code;
        for (const char* use: {"kept:read()", "return kept.size", "return kept.path", "kept:write('x')"}) {
            EXPECT_TRUE(call(use).ends_with("this job has ended")) << use;
        }
    }
}

TEST_F(ScriptFilesTest, theJobCanEndWhileAFileIsReadOrCopied) {
    put(inside("large"), std::string(30 << 20, 'x'));
    for (const char* code: {"file('large'):read()", "file('copy'):write(file('large'))", "files()"}) {
        start(code);
        drive(true);
        ASSERT_FALSE(ended);
        job->cancel();
        EXPECT_EQ(ended, End::CANCELLED);
    }
    files.reset();  // And the folder goes: see TearDown()
}

/// Lua does not come back from an error to the function of C++ which it happened in. Whatever that has stays for ever
TEST_F(ScriptFilesTest, anErrorOfLuaDoesNotKeepTheFolder) {
    static struct {
        lua_Alloc allocate;
        void* data;
    } real;
    add("noMemory", [](lua_State* L) {
        real.allocate = lua_getallocf(L, &real.data);
        lua_setallocf(
                L,
                [](void* data, void* block, size_t before, size_t size) {
                    return size > 100000 ? nullptr : real.allocate(data, block, before, size);
                },
                real.data);
        return 0;
    });
    add("memory", [](lua_State* L) {
        lua_setallocf(L, real.allocate, real.data);
        return 0;
    });
    EXPECT_EQ(run(R"LUA(
        local f = file('a')
        f:write(('x'):rep(300000))
        f:read(1)
        noMemory()
        local ok, why = pcall(function() return f:read(200000) end)
        memory()
        return tostring(ok), why, #f:read(200000))LUA"),
              "false|not enough memory|200000");
    const std::weak_ptr<ScriptFiles> kept = files;
    job.reset();
    files.reset();
    EXPECT_TRUE(kept.expired());
}

#ifndef _WIN32  // There the calls of the system cannot be replaced
/// Holds a thread at one place until the test lets it go on, or for some seconds if the test waits for the thread
class Gate {
public:
    /// In the thread
    void hold() {
        std::unique_lock lock(mutex);
        reached = true;
        changed.notify_all();
        timedOut = !changed.wait_for(lock, std::chrono::seconds(10), [this]() { return isOpen; });
    }
    void waitUntilReached() {
        std::unique_lock lock(mutex);
        EXPECT_TRUE(changed.wait_for(lock, std::chrono::seconds(10), [this]() { return reached; }));
    }
    void open() {
        std::lock_guard lock(mutex);
        isOpen = true;
        changed.notify_all();
    }
    bool timedOut = false;  ///< To be read when the thread has ended

private:
    std::mutex mutex;
    std::condition_variable changed;
    bool reached = false;
    bool isOpen = false;
};

/// The user has pressed Cancel. The next job and the end of the program wait for the disk then
TEST_F(ScriptFilesTest, theThreadStopsReadingWhenTheJobEnds) {
    for (const char* code: {"file('large'):read()", "file('copy'):write(file('large'))"}) {
        files.reset();
        makeFiles({});
        put(inside("large"), std::string(30 << 20, 'x'));
        Gate gate;
        int reads = 0;
        xoj::test::onRead = [&]() {
            if (++reads == 1) {
                gate.hold();
            }
        };
        start(code);
        drive(true);
        gate.waitUntilReached();
        job->cancel();
        files.reset();
        gate.open();
        xoj::util::LeavableThread::joinLeft();
        xoj::test::onRead = nullptr;
        EXPECT_EQ(reads, 1) << code;
    }
}

TEST_F(ScriptFilesTest, theThreadStopsWritingManyTextsWhenTheJobEnds) {
    Gate gate;
    int made = 0;
    xoj::test::onMakeFolder = [&](const char*) {
        if (++made == 1) {
            gate.hold();
        }
    };
    start("for i = 1, 100 do file('in/' .. i):write('') end flush()");
    drive(true);
    gate.waitUntilReached();
    job->cancel();
    files.reset();
    gate.open();
    xoj::util::LeavableThread::joinLeft();
    xoj::test::onMakeFolder = nullptr;
    EXPECT_EQ(made, 1);
}

TEST_F(ScriptFilesTest, whatWasNotBegunWhenTheJobEndsIsNotDone) {
    put(inside("large"), std::string(1000, 'x'));
    Gate gate;
    int made = 0;
    xoj::test::onRead = [&]() { gate.hold(); };
    xoj::test::onMakeFolder = [&](const char*) { ++made; };
    start("file('large'):read()");
    drive(true);
    gate.waitUntilReached();
    job->cancel();
    start("file('in/a'):write('x') flush()");
    drive(true);
    job->cancel();
    files.reset();
    gate.open();
    xoj::util::LeavableThread::joinLeft();
    xoj::test::onRead = nullptr;
    xoj::test::onMakeFolder = nullptr;
    EXPECT_EQ(made, 0);
}

TEST_F(ScriptFilesTest, aCopyOfAFileWhichChangesIsNotTaken) {
    put(inside("large"), std::string(10 << 20, 'x'));
    int reads = 0;
    xoj::test::onRead = [&]() {
        if (++reads == 2) {
            std::ofstream(inside("large"), std::ios::app) << "more";
        }
    };
    EXPECT_EQ(run("file('copy'):write(file('large'))"), "failed: \"large\" was changed while it was read.");
    xoj::test::onRead = nullptr;
}

/// A large folder takes a while: the window must neither do it nor wait for it
TEST_F(ScriptFilesTest, theThreadDeletesTheFolder) {
    EXPECT_EQ(run("file('a'):write('x') flush()"), "");
    Gate gate;
    const auto window = std::this_thread::get_id();
    bool byWindow = false;
    int deleted = 0;
    xoj::test::onUnlink = [&](const char*) {
        byWindow = byWindow || std::this_thread::get_id() == window;
        if (++deleted == 1) {
            gate.hold();
        }
    };
    job.reset();
    files.reset();
    gate.open();
    xoj::util::LeavableThread::joinLeft();
    xoj::test::onUnlink = nullptr;
    EXPECT_GT(deleted, 0);
    EXPECT_FALSE(byWindow);
    EXPECT_FALSE(gate.timedOut) << "the window has waited for it";
}
#endif

TEST_F(ScriptFilesTest, thePlaceOfTheFoldersIsAbsolute) { EXPECT_TRUE(ScriptFiles::parentFolder().is_absolute()); }

TEST_F(ScriptFilesTest, thereCanBeNoFolder) {
    std::string error;
    EXPECT_FALSE(ScriptFiles::create(outside / "secret.txt" / "jobs", {}, error));
    EXPECT_TRUE(error.starts_with("There can be no folder for the files of the plugin: ")) << error;
}

}  // namespace

#endif
