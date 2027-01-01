/*
 * Xournal++
 *
 * Unit tests for plugin permissions: parsing, path confinement, standard library restrictions and bypass attempts.
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <cctype>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <config-features.h>
#include <config-test.h>
#include <gtest/gtest.h>

#include "control/Control.h"
#include "control/settings/Settings.h"
#include "gui/GladeSearchpath.h"
#include "plugin/Plugin.h"
#include "plugin/PluginChoices.h"
#include "plugin/PluginPermissions.h"

#include "TempDir.h"
#include "filesystem.h"

#ifdef ENABLE_PLUGINS

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}

namespace {

using xoj::plugin::PathCheck;
using xoj::plugin::Permission;
using xoj::plugin::PermissionSet;
using xoj::plugin::resolveInsidePluginFolder;

/// Creates a real compiled Lua binary chunk string using an unrestricted Lua state
std::string makeBinaryChunk(const char* luaSource) {
    lua_State* L = luaL_newstate();
    luaL_openlibs(L);
    std::string result;
    if (luaL_loadstring(L, luaSource) == LUA_OK) {
        auto writer = [](lua_State*, const void* p, size_t sz, void* ud) -> int {
            static_cast<std::string*>(ud)->append(static_cast<const char*>(p), sz);
            return 0;
        };
        lua_dump(L, writer, &result, 0);
    }
    lua_close(L);
    return result;
}

/// Helper that creates a plugin in a temp folder and loads it against a headless Control
struct RestrictedPlugin {
    xoj::test::TempDir root;
    fs::path pluginDir;
    GladeSearchpath paths;
    std::unique_ptr<Control> control;
    std::unique_ptr<Plugin> plugin;

    RestrictedPlugin(const std::string& iniPermsLine, const std::string& mainLua,
                     const std::string& pluginFolderName = "myplug"):
            pluginDir(root / pluginFolderName) {
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        control = std::make_unique<Control>(nullptr, &paths);
        fs::create_directories(pluginDir);
        {
            std::ofstream ini(pluginDir / "plugin.ini");
            ini << "[default]\nenabled=true\n\n[plugin]\nmainfile=main.lua\n";
            if (!iniPermsLine.empty()) {
                ini << iniPermsLine << "\n";
            }
        }
        {
            std::ofstream lua(pluginDir / "main.lua", std::ios::binary);
            lua.write(mainLua.data(), static_cast<std::streamsize>(mainLua.size()));
        }
        plugin = std::make_unique<Plugin>(control.get(), pluginFolderName, pluginDir);
        plugin->loadScript();
    }

    ~RestrictedPlugin() {
        plugin.reset();
        control.reset();
    }

    std::string getGlobalString(const char* name) const {
        lua_State* L = plugin->getLuaState();
        if (!L) {
            return "";
        }
        lua_getglobal(L, name);
        size_t len = 0;
        const char* s = lua_tolstring(L, -1, &len);
        std::string out = s ? std::string(s, len) : "";
        lua_pop(L, 1);
        return out;
    }

    bool getGlobalBool(const char* name) const {
        lua_State* L = plugin->getLuaState();
        if (!L) {
            return false;
        }
        lua_getglobal(L, name);
        const bool v = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
        return v;
    }
};

// ---------------------------------------------------------------- PermissionSet parsing & algebra

TEST(PluginPermissionsTest, parsesMissingEmptyKnownAndUnknownLists) {
    const PermissionSet unlisted = PermissionSet::parse(nullptr);
    EXPECT_TRUE(unlisted.isUnlisted());
    EXPECT_TRUE(unlisted.isEverything());
    EXPECT_TRUE(unlisted.has(Permission::FILES));
    EXPECT_TRUE(unlisted.has(Permission::PROCESSES));
    EXPECT_TRUE(unlisted.has(Permission::EDIT));
    EXPECT_TRUE(unlisted.has(Permission::EVERYTHING));
    EXPECT_TRUE(unlisted.unknownNames().empty());

    const PermissionSet empty = PermissionSet::parse("");
    EXPECT_FALSE(empty.isUnlisted());
    EXPECT_TRUE(empty.isEmpty());
    EXPECT_FALSE(empty.has(Permission::FILES));
    EXPECT_FALSE(empty.has(Permission::PROCESSES));
    EXPECT_FALSE(empty.has(Permission::EDIT));
    EXPECT_FALSE(empty.has(Permission::EVERYTHING));
    EXPECT_TRUE(empty.unknownNames().empty());

    const PermissionSet spacesOnly = PermissionSet::parse("  , ,  ");
    EXPECT_TRUE(spacesOnly.isEmpty());
    EXPECT_TRUE(spacesOnly.unknownNames().empty());

    const PermissionSet combo = PermissionSet::parse(" files , processes ");
    EXPECT_FALSE(combo.isUnlisted());
    EXPECT_FALSE(combo.isEverything());
    EXPECT_TRUE(combo.has(Permission::FILES));
    EXPECT_TRUE(combo.has(Permission::PROCESSES));
    EXPECT_FALSE(combo.has(Permission::EDIT));
    EXPECT_EQ(combo.serialize(), "files,processes");

    const PermissionSet explicitAll = PermissionSet::parse("files, everything");
    EXPECT_FALSE(explicitAll.isUnlisted());
    EXPECT_TRUE(explicitAll.isEverything());
    EXPECT_TRUE(explicitAll.has(Permission::EDIT));
    EXPECT_EQ(explicitAll.serialize(), "everything");

    const PermissionSet withUnknown = PermissionSet::parse("files, network, Files, network, edit");
    EXPECT_TRUE(withUnknown.has(Permission::FILES));
    EXPECT_TRUE(withUnknown.has(Permission::EDIT));
    EXPECT_FALSE(withUnknown.has(Permission::PROCESSES));
    EXPECT_EQ(withUnknown.unknownNames(), (std::vector<std::string>{"network", "Files"}));
    EXPECT_NE(withUnknown.describeUnknownWarning().find("network"), std::string::npos);
    EXPECT_NE(withUnknown.describeUnknownWarning().find("Files"), std::string::npos);

    const PermissionSet onlyUnknown = PermissionSet::parse("magic");
    EXPECT_TRUE(onlyUnknown.isEmpty());
    EXPECT_FALSE(onlyUnknown.isUnlisted());
    EXPECT_EQ(onlyUnknown.unknownNames(), (std::vector<std::string>{"magic"}));
}

TEST(PluginPermissionsTest, subsetAddedOverAndSerializationRoundTrip) {
    const PermissionSet none = PermissionSet::empty();
    const PermissionSet files = PermissionSet::parse("files");
    const PermissionSet filesProc = PermissionSet::parse("files,processes");
    const PermissionSet all = PermissionSet::parse("everything");
    const PermissionSet unlisted = PermissionSet::unlisted();

    EXPECT_TRUE(none.isSubsetOf(none));
    EXPECT_TRUE(none.isSubsetOf(files));
    EXPECT_TRUE(files.isSubsetOf(filesProc));
    EXPECT_FALSE(filesProc.isSubsetOf(files));
    EXPECT_TRUE(filesProc.isSubsetOf(all));
    EXPECT_FALSE(all.isSubsetOf(filesProc));
    EXPECT_TRUE(all.isSubsetOf(unlisted));
    EXPECT_TRUE(unlisted.isSubsetOf(all));

    const PermissionSet diff = filesProc.addedOver(files);
    EXPECT_FALSE(diff.has(Permission::FILES));
    EXPECT_TRUE(diff.has(Permission::PROCESSES));

    for (const PermissionSet& s: {none, files, filesProc, all}) {
        const PermissionSet back = PermissionSet::fromStored(s.serialize());
        EXPECT_TRUE(s.sameGrant(back)) << s.serialize();
    }
}

TEST(PluginPermissionsTest, userFacingTextsNeverPromiseSecurity) {
    const std::vector<PermissionSet> sets = {
            PermissionSet::empty(),
            PermissionSet::parse("files"),
            PermissionSet::parse("processes"),
            PermissionSet::parse("edit"),
            PermissionSet::parse("files,processes,edit"),
            PermissionSet::parse("everything"),
            PermissionSet::unlisted(),
            PermissionSet::parse("files,bogus"),
    };
    for (const auto& set: sets) {
        std::string allText = set.describeShort() + " " + set.describeDetails() + " " + set.describeUnknownWarning();
        std::transform(allText.begin(), allText.end(), allText.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        EXPECT_EQ(allText.find("safe"), std::string::npos) << allText;
        EXPECT_EQ(allText.find("secure"), std::string::npos) << allText;
        EXPECT_EQ(allText.find("sandbox"), std::string::npos) << allText;
    }
}

// ---------------------------------------------------------------- resolveInsidePluginFolder

TEST(PluginPermissionsTest, resolveInsidePluginFolderBlocksEscapesAndSymlinks) {
    xoj::test::TempDir tmp;
    const fs::path plug = tmp / "plug";
    const fs::path sibling = tmp / "plug_sibling";
    const fs::path sub = plug / "sub";
    fs::create_directories(sub);
    fs::create_directories(sibling);

    std::ofstream(plug / "ok.lua") << "return 1";
    std::ofstream(sub / "nested.lua") << "return 2";
    std::ofstream(tmp / "outside.lua") << "return 3";
    std::ofstream(sibling / "trap.lua") << "return 4";

    PathCheck st = PathCheck::OUTSIDE;
    EXPECT_TRUE(resolveInsidePluginFolder(plug, "ok.lua", &st).has_value());
    EXPECT_EQ(st, PathCheck::INSIDE);

    EXPECT_TRUE(resolveInsidePluginFolder(plug, "sub/nested.lua", &st).has_value());
    EXPECT_EQ(st, PathCheck::INSIDE);

    EXPECT_TRUE(resolveInsidePluginFolder(plug, "sub/../ok.lua", &st).has_value());
    EXPECT_EQ(st, PathCheck::INSIDE);

    EXPECT_FALSE(resolveInsidePluginFolder(plug, "../outside.lua", &st).has_value());
    EXPECT_EQ(st, PathCheck::OUTSIDE);

    EXPECT_FALSE(resolveInsidePluginFolder(plug, "sub/../../outside.lua", &st).has_value());
    EXPECT_EQ(st, PathCheck::OUTSIDE);

    EXPECT_FALSE(resolveInsidePluginFolder(plug, "../plug_sibling/trap.lua", &st).has_value());
    EXPECT_EQ(st, PathCheck::OUTSIDE);

    EXPECT_FALSE(resolveInsidePluginFolder(plug, tmp / "outside.lua", &st).has_value());
    EXPECT_EQ(st, PathCheck::OUTSIDE);

    EXPECT_TRUE(resolveInsidePluginFolder(plug, plug / "ok.lua", &st, true).has_value());
    EXPECT_EQ(st, PathCheck::INSIDE);
    EXPECT_FALSE(resolveInsidePluginFolder(plug, plug / "ok.lua", &st, false).has_value());
    EXPECT_EQ(st, PathCheck::OUTSIDE);

    EXPECT_FALSE(resolveInsidePluginFolder(plug, "missing.lua", &st).has_value());
    EXPECT_EQ(st, PathCheck::MISSING);

    EXPECT_FALSE(resolveInsidePluginFolder(plug, ".", &st).has_value());
    EXPECT_FALSE(resolveInsidePluginFolder(plug, "sub", &st).has_value());

#ifndef _WIN32
    fs::create_symlink(tmp / "outside.lua", plug / "sym_file.lua");
    EXPECT_FALSE(resolveInsidePluginFolder(plug, "sym_file.lua", &st).has_value());
    EXPECT_EQ(st, PathCheck::OUTSIDE);

    fs::create_symlink(sibling, plug / "sym_dir");
    EXPECT_FALSE(resolveInsidePluginFolder(plug, "sym_dir/trap.lua", &st).has_value());
    EXPECT_EQ(st, PathCheck::OUTSIDE);

    fs::create_symlink(tmp / "does_not_exist.lua", plug / "sym_broken.lua");
    EXPECT_FALSE(resolveInsidePluginFolder(plug, "sym_broken.lua", &st).has_value());
    EXPECT_EQ(st, PathCheck::OUTSIDE);
#endif
}

// ---------------------------------------------------------------- Permission matrix (what is there and what is not)

TEST(PluginPermissionsTest, libraryMatrixForEveryPermissionCombination) {
    struct Case {
        std::string ini;
        bool hasFiles;
        bool hasProcesses;
        bool hasEdit;
        bool hasEverything;
    };
    const std::vector<Case> cases = {
            {"permissions=", false, false, false, false},
            {"permissions=files", true, false, false, false},
            {"permissions=processes", false, true, false, false},
            {"permissions=edit", false, false, true, false},
            {"permissions=files,processes", true, true, false, false},
            {"permissions=everything", true, true, true, true},
            {"", true, true, true, true},  // missing key -> everything
    };

    const char* probe = R"LUA(
        local p = xoj.plugin.permissions()
        r_p_files = p.files
        r_p_processes = p.processes
        r_p_edit = p.edit
        r_p_everything = p.everything

        r_os_execute = (os.execute ~= nil)
        r_io_popen = (io.popen ~= nil)
        r_io_open = (io.open ~= nil)
        r_io_input = (io.input ~= nil)
        r_io_output = (io.output ~= nil)
        r_io_lines = (io.lines ~= nil)
        r_io_tmpfile = (io.tmpfile ~= nil)
        r_os_remove = (os.remove ~= nil)
        r_os_rename = (os.rename ~= nil)
        r_os_tmpname = (os.tmpname ~= nil)
        r_debug = (debug ~= nil)
        r_loaded_debug = (package.loaded.debug ~= nil)
        r_os_exit = (os.exit ~= nil)
        r_loaded_os_exit = (package.loaded.os.exit ~= nil)
        r_req_os_exit = (require("os").exit ~= nil)
        r_os_setlocale = (os.setlocale ~= nil)
        r_string_dump = (string.dump ~= nil)
        r_str_mt_dump = (("").dump ~= nil)
        r_loadlib = (package.loadlib ~= nil)
        r_cpath_empty = (package.cpath == "")
        r_searcher3 = (package.searchers[3] ~= nil)
        r_searcher4 = (package.searchers[4] ~= nil)
        r_loaded_io_open = (package.loaded.io.open ~= nil)
        r_loaded_os_exec = (package.loaded.os.execute ~= nil)
        r_req_io_open = (require("io").open ~= nil)
        r_req_os_exec = (require("os").execute ~= nil)
    )LUA";

    for (const auto& c: cases) {
        SCOPED_TRACE(c.ini.empty() ? "<missing>" : c.ini);
        RestrictedPlugin sp(c.ini, probe);
        ASSERT_TRUE(sp.plugin->isValid()) << sp.plugin->getLoadProblem();

        EXPECT_EQ(sp.getGlobalBool("r_p_files"), c.hasFiles);
        EXPECT_EQ(sp.getGlobalBool("r_p_processes"), c.hasProcesses);
        EXPECT_EQ(sp.getGlobalBool("r_p_edit"), c.hasEdit);
        EXPECT_EQ(sp.getGlobalBool("r_p_everything"), c.hasEverything);

        EXPECT_EQ(sp.getGlobalBool("r_os_execute"), c.hasProcesses);
        EXPECT_EQ(sp.getGlobalBool("r_io_popen"), c.hasProcesses);
        EXPECT_EQ(sp.getGlobalBool("r_loaded_os_exec"), c.hasProcesses);
        EXPECT_EQ(sp.getGlobalBool("r_req_os_exec"), c.hasProcesses);

        EXPECT_EQ(sp.getGlobalBool("r_io_open"), c.hasFiles);
        EXPECT_EQ(sp.getGlobalBool("r_io_input"), c.hasFiles);
        EXPECT_EQ(sp.getGlobalBool("r_io_output"), c.hasFiles);
        EXPECT_EQ(sp.getGlobalBool("r_io_lines"), c.hasFiles);
        EXPECT_EQ(sp.getGlobalBool("r_io_tmpfile"), c.hasFiles);
        EXPECT_EQ(sp.getGlobalBool("r_os_remove"), c.hasFiles);
        EXPECT_EQ(sp.getGlobalBool("r_os_rename"), c.hasFiles);
        EXPECT_EQ(sp.getGlobalBool("r_os_tmpname"), c.hasFiles);
        EXPECT_EQ(sp.getGlobalBool("r_loaded_io_open"), c.hasFiles);
        EXPECT_EQ(sp.getGlobalBool("r_req_io_open"), c.hasFiles);

        EXPECT_EQ(sp.getGlobalBool("r_debug"), c.hasEverything);
        EXPECT_EQ(sp.getGlobalBool("r_loaded_debug"), c.hasEverything);
        EXPECT_EQ(sp.getGlobalBool("r_os_exit"), c.hasEverything);
        EXPECT_EQ(sp.getGlobalBool("r_loaded_os_exit"), c.hasEverything);
        EXPECT_EQ(sp.getGlobalBool("r_req_os_exit"), c.hasEverything);
        EXPECT_EQ(sp.getGlobalBool("r_os_setlocale"), c.hasEverything);
        EXPECT_EQ(sp.getGlobalBool("r_string_dump"), c.hasEverything);
        EXPECT_EQ(sp.getGlobalBool("r_str_mt_dump"), c.hasEverything);
        EXPECT_EQ(sp.getGlobalBool("r_loadlib"), c.hasEverything);
        EXPECT_EQ(sp.getGlobalBool("r_cpath_empty"), !c.hasEverything);
        EXPECT_EQ(sp.getGlobalBool("r_searcher3"), c.hasEverything);
        EXPECT_EQ(sp.getGlobalBool("r_searcher4"), c.hasEverything);
    }
}

// ---------------------------------------------------------------- Bypass attempts

TEST(PluginPermissionsTest, bypassAttemptsWithoutPermissionsAllFail) {
    const std::string binaryChunk = makeBinaryChunk("return 42");
    ASSERT_FALSE(binaryChunk.empty());

    xoj::test::TempDir root;
    const fs::path plugDir = root / "plug";
    const fs::path siblingDir = root / "plug_evil";
    fs::create_directories(plugDir / "sub");
    fs::create_directories(siblingDir);

    std::ofstream(plugDir / "helper.lua") << "return 'from-helper'";
    {
        std::ofstream data(plugDir / "sub" / "data.txt", std::ios::binary);
        data.write("hello\0world", 11);
    }
    {
        std::ofstream bin(plugDir / "compiled.luac", std::ios::binary);
        bin.write(binaryChunk.data(), static_cast<std::streamsize>(binaryChunk.size()));
    }
    std::ofstream(root / "secret.lua") << "return 'SECRET'";
    std::ofstream(siblingDir / "trap.lua") << "return 'SIBLING'";
#ifndef _WIN32
    fs::create_symlink(root / "secret.lua", plugDir / "sym_secret.lua");
    fs::create_symlink(siblingDir, plugDir / "sym_dir");
#endif

    // Escape binary chunk as Lua \ddd escapes
    std::string luaBinLit;
    for (unsigned char b: binaryChunk) {
        luaBinLit += "\\" + std::to_string(static_cast<int>(b));
    }

    const std::string script = std::string(R"LUA(
        local outsideFile = [==[)LUA") +
                               (root / "secret.lua").string() + R"LUA(]==]
        local outsideDir = [==[)LUA" +
                               root.path().string() + R"LUA(]==]
        local binChunk = ")LUA" +
                               luaBinLit + R"LUA("

        -- 1. Own-folder require, loadfile, dofile, searchpath, readFile still work
        assert(require("helper") == "from-helper")
        assert(assert(loadfile("helper.lua"))() == "from-helper")
        assert(dofile("helper.lua") == "from-helper")
        assert(package.searchpath("helper", "?.lua") ~= nil)
        assert(xoj.plugin.readFile("sub/data.txt") == "hello\0world")
        local missing, missingErr = xoj.plugin.readFile("sub/nope.txt")
        assert(missing == nil and type(missingErr) == "string")

        -- 2. require("debug") and clearing package.loaded.io / debug
        assert(not pcall(require, "debug"))
        package.loaded.io = nil
        assert(not pcall(require, "io"))

        -- 3. String metatable has no dump or debug
        local mt = getmetatable("")
        assert(mt == nil or (mt.__index.dump == nil and mt.getregistry == nil))

        -- 4. load() rejects binary chunks (string and reader function, modes nil / "b" / "bt"), accepts text
        assert(assert(load("return 7"))() == 7)
        assert(assert(load("return x", "chunk", "t", { x = 9 }))() == 9)
        local f1, e1 = load(binChunk)
        assert(f1 == nil and type(e1) == "string")
        local f2 = load(binChunk, "bin", "b")
        assert(f2 == nil)
        local f3 = load(binChunk, "bin", "bt")
        assert(f3 == nil)
        local sent = false
        local f4 = load(function() if not sent then sent = true return binChunk end end, "bin", "bt")
        assert(f4 == nil)

        -- 5. loadfile / dofile reject binary chunks even inside own folder
        local fb = loadfile("compiled.luac", "bt")
        assert(fb == nil)
        assert(not pcall(dofile, "compiled.luac"))

        -- 6. loadfile / dofile reject nil (stdin), .., absolute, sibling prefix
        assert(not pcall(loadfile))
        assert(not pcall(dofile))
        for _, bad in ipairs({ "../secret.lua", "sub/../../secret.lua", outsideFile, "../plug_evil/trap.lua" }) do
            local okL, errL = pcall(loadfile, bad)
            assert(not okL and errL:find("files", 1, true), "loadfile allowed: " .. bad)
            local okD, errD = pcall(dofile, bad)
            assert(not okD and errD:find("files", 1, true), "dofile allowed: " .. bad)
            local okR, errR = pcall(xoj.plugin.readFile, bad)
            assert(not okR and errR:find("files", 1, true), "readFile allowed: " .. bad)
        end

        -- 7. Mutating package.path, package.searchpath and package.preload cannot escape own folder
        assert(next(package.preload) == nil)
        assert(not pcall(require, "../secret"))
        package.path = outsideDir .. "/?.lua"
        assert(not pcall(require, "secret"))
        local sp1 = package.searchpath("secret", outsideDir .. "/?.lua")
        assert(sp1 == nil)
        local sp2 = package.searchpath("secret", "../?.lua")
        assert(sp2 == nil)
        assert(not pcall(xoj.plugin.readFile, "sub/data.txt\0extra"))
        local dirData = xoj.plugin.readFile("sub")
        assert(dirData == nil)

        -- 8. xoj.process.run errors naming "processes" and plugin.ini
        local okP, errP = pcall(xoj.process.run, { argv = { "true" } })
        assert(not okP and errP:find("processes", 1, true) and errP:find("plugin.ini", 1, true), tostring(errP))

        -- 9. Symlink checks (when created on POSIX)
        )LUA"
#ifndef _WIN32
                               + R"LUA(
        for _, sym in ipairs({ "sym_secret.lua", "sym_dir/trap.lua" }) do
            local okL, errL = pcall(loadfile, sym)
            assert(not okL and errL:find("files", 1, true), "loadfile followed symlink: " .. sym)
            local okD, errD = pcall(dofile, sym)
            assert(not okD and errD:find("files", 1, true), "dofile followed symlink: " .. sym)
            local okR, errR = pcall(xoj.plugin.readFile, sym)
            assert(not okR and errR:find("files", 1, true), "readFile followed symlink: " .. sym)
        end
        package.path = [==[)LUA" +
                               plugDir.string() + R"LUA(/?.lua]==]
        assert(not pcall(require, "sym_secret"))
        assert(package.searchpath("sym_secret", "?.lua") == nil)
        )LUA"
#endif
                               + "\nall_passed = true\n";

    std::ofstream(plugDir / "plugin.ini") << "[default]\nenabled=true\n\n[plugin]\nmainfile=main.lua\npermissions=\n";
    std::ofstream(plugDir / "main.lua") << script;

    GladeSearchpath paths;
    paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
    paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
    auto control = std::make_unique<Control>(nullptr, &paths);
    auto plugin = std::make_unique<Plugin>(control.get(), "plug", plugDir);
    plugin->loadScript();
    ASSERT_TRUE(plugin->isValid()) << plugin->getLoadProblem();

    lua_getglobal(plugin->getLuaState(), "all_passed");
    EXPECT_TRUE(lua_toboolean(plugin->getLuaState(), -1) != 0);
    lua_pop(plugin->getLuaState(), 1);
}

TEST(PluginPermissionsTest, binaryMainfileRejectedWithoutEverythingAllowedWithEverything) {
    const std::string binaryChunk = makeBinaryChunk("ran_binary = true");
    ASSERT_FALSE(binaryChunk.empty());

    RestrictedPlugin restricted("permissions=files,processes,edit", binaryChunk);
    EXPECT_FALSE(restricted.plugin->isValid());
    EXPECT_NE(restricted.plugin->getLoadProblem().find("binary"), std::string::npos)
            << restricted.plugin->getLoadProblem();

    RestrictedPlugin unrestricted("permissions=everything", binaryChunk);
    EXPECT_TRUE(unrestricted.plugin->isValid()) << unrestricted.plugin->getLoadProblem();
    EXPECT_TRUE(unrestricted.getGlobalBool("ran_binary"));
}

TEST(PluginPermissionsTest, pluginChoicesKeepTheNamesOfThePrograms) {
    xoj::test::TempDir dir;
    const fs::path settingsFile = dir / "settings.xml";
    const xoj::plugin::PluginIdentity named{"named", {{dir / "named", false}}};
    const xoj::plugin::PluginIdentity none{"none", {{dir / "none", false}}};
    const xoj::plugin::PluginIdentity any{"any", {{dir / "any", false}}};
    const xoj::plugin::PluginIdentity edited{"edited", {{dir / "edited", false}}};
    {
        Settings s(settingsFile);
        xoj::plugin::PluginChoices choices(s);
        choices.write({{named, {true, false, std::string("processes"), std::string("talker, git")}},
                       {none, {true, false, std::string("processes"), std::string("")}},
                       {any, {true, false, std::string("processes"), std::nullopt}}});
        s.getCustomElement("plugins").child("programs").setBool("edited", true);  // By hand
        s.save();
        s.flush();
    }
    Settings reread(settingsFile);
    ASSERT_TRUE(reread.load());
    xoj::plugin::PluginChoices choices(reread);
    EXPECT_EQ(choices.read(named).allowedPrograms, std::optional<std::string>("talker, git"));
    EXPECT_EQ(choices.read(none).allowedPrograms, std::optional<std::string>(""));
    EXPECT_EQ(choices.read(any).allowedPrograms, std::nullopt);
    EXPECT_EQ(choices.read(edited).allowedPrograms, std::optional<std::string>("")) << "no program, not any";
}

TEST(PluginPermissionsTest, pluginChoicesRoundTripsAllowedPermissionsIncludingEmpty) {
    xoj::test::TempDir dir;
    const fs::path settingsFile = dir / "settings.xml";
    const xoj::plugin::PluginIdentity idA{"plugA", {{dir / "plugA", false}}};
    const xoj::plugin::PluginIdentity idEmpty{"plugEmpty", {{dir / "plugEmpty", false}}};
    const xoj::plugin::PluginIdentity idUnset{"plugUnset", {{dir / "plugUnset", false}}};

    {
        Settings s(settingsFile);
        // Pre-populate an entry for an uninstalled plugin: write() must keep it
        s.getCustomElement("plugins").child("permissions").setString("uninstalled", "files");
        xoj::plugin::PluginChoices choices(s);
        choices.write({
                {idA, {true, false, std::string("files,processes")}},
                {idEmpty, {true, false, std::string("")}},
                {idUnset, {false, false, std::nullopt}},
        });
        s.save();
        s.flush();
    }

    Settings reread(settingsFile);
    ASSERT_TRUE(reread.load());
    xoj::plugin::PluginChoices choices(reread);

    const auto cA = choices.read(idA);
    ASSERT_TRUE(cA.allowedPermissions.has_value());
    EXPECT_EQ(*cA.allowedPermissions, "files,processes");

    const auto cEmpty = choices.read(idEmpty);
    ASSERT_TRUE(cEmpty.allowedPermissions.has_value());
    EXPECT_EQ(*cEmpty.allowedPermissions, "");

    const auto cUnset = choices.read(idUnset);
    EXPECT_FALSE(cUnset.allowedPermissions.has_value());

    std::string kept;
    EXPECT_TRUE(reread.getCustomElement("plugins").child("permissions").getString("uninstalled", kept));
    EXPECT_EQ(kept, "files");

    EXPECT_FALSE(choices.hasAdoptedPermissions());
    choices.markPermissionsAdopted();
    EXPECT_TRUE(choices.hasAdoptedPermissions());
    reread.save();
    reread.flush();

    Settings reread2(settingsFile);
    ASSERT_TRUE(reread2.load());
    xoj::plugin::PluginChoices choices2(reread2);
    EXPECT_TRUE(choices2.hasAdoptedPermissions());
}

TEST(PluginPermissionsTest, mainfileValidationAndRestrictedStdlibErrorPaths) {
    xoj::test::TempDir root;
    GladeSearchpath paths;
    paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
    paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
    Control control(nullptr, &paths);

    std::ofstream(root / "outside.lua") << "ran = true";

    auto tryLoad = [&](const std::string& folderName, const std::string& iniBody) {
        const fs::path plugDir = root / folderName;
        fs::create_directories(plugDir / "sub");
        std::ofstream(plugDir / "sub" / "ok.lua") << "ran = true";
        std::ofstream(plugDir / "plugin.ini") << "[default]\nenabled=true\n\n[plugin]\n" << iniBody;
        auto plugin = std::make_unique<Plugin>(&control, folderName, plugDir);
        plugin->loadScript();
        return plugin;
    };

    // Valid nested mainfile works with and without files permission
    EXPECT_TRUE(tryLoad("ok_no_files", "mainfile=sub/ok.lua\npermissions=\n")->isValid());
    EXPECT_TRUE(tryLoad("ok_with_files", "mainfile=sub/ok.lua\npermissions=files\n")->isValid());

    // Empty and escaping mainfiles are rejected in both modes
    EXPECT_FALSE(tryLoad("empty_no_files", "permissions=\n")->isValid());
    EXPECT_FALSE(tryLoad("empty_with_files", "permissions=files\n")->isValid());
    EXPECT_FALSE(tryLoad("dotdot_no_files", "mainfile=../outside.lua\npermissions=\n")->isValid());
    EXPECT_FALSE(tryLoad("dotdot_with_files", "mainfile=../outside.lua\npermissions=files\n")->isValid());

#ifndef _WIN32
    {
        const fs::path symPlug = root / "sym_main";
        fs::create_directories(symPlug);
        fs::create_symlink(root / "outside.lua", symPlug / "link.lua");
        std::ofstream(symPlug / "plugin.ini")
                << "[default]\nenabled=true\n\n[plugin]\nmainfile=link.lua\npermissions=\n";
        Plugin p(&control, "sym_main", symPlug);
        p.loadScript();
        EXPECT_FALSE(p.isValid());
    }
#endif

    // Restricted stdlib error paths (NUL bytes, missing files, bad package.path) return clean Lua errors
    RestrictedPlugin rp("permissions=", R"LUA(
        local ok1, e1 = pcall(loadfile, "a\0b.lua")
        local ok2, e2 = pcall(dofile, "a\0b.lua")
        local ok3, e3 = pcall(package.searchpath, "a\0b", "?.lua")
        local fn4, e4 = loadfile("does_not_exist.lua")
        local ok5, e5 = pcall(dofile, "does_not_exist.lua")
        local savedPath = package.path
        package.path = 123
        local ok6, e6 = pcall(require, "anything")
        package.path = savedPath
        all_clean = (not ok1) and (not ok2) and (not ok3) and (fn4 == nil and type(e4) == "string") and
                    (not ok5) and (not ok6)
    )LUA");
    ASSERT_TRUE(rp.plugin->isValid()) << rp.plugin->getLoadProblem();
    EXPECT_TRUE(rp.getGlobalBool("all_clean"));
}

}  // namespace

#endif
