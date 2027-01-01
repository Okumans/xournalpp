/*
 * Xournal++
 *
 * Characterization tests for what the shipped plugins use of io, os, require and app functions with files.
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <set>
#include <string>
#include <vector>

#include <config-features.h>
#include <config-test.h>
#include <glib.h>
#include <gtest/gtest.h>

#include "util/PathUtil.h"

#include "filesystem.h"

#ifdef ENABLE_PLUGINS

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}

namespace {

std::string mainfileOf(const fs::path& pluginDir) {
    GKeyFile* config = g_key_file_new();
    const bool loaded = g_key_file_load_from_file(config, Util::toGFilename(pluginDir / "plugin.ini").c_str(),
                                                  G_KEY_FILE_NONE, nullptr);
    EXPECT_TRUE(loaded) << pluginDir;
    char* mainfile = g_key_file_get_string(config, "plugin", "mainfile", nullptr);
    std::string result = mainfile ? mainfile : "";
    g_free(mainfile);
    g_key_file_free(config);
    return result;
}

/// Runs a shipped plugin with spies on io, os, require and app file functions; returns the recorded capability tags.
std::set<std::string> probeShippedPlugin(const std::string& pluginName, const std::string& extraLua,
                                         std::string& errorOut) {
    const fs::path pluginDir = fs::path(PROJECT_SOURCE_DIR) / "plugins" / pluginName;
    const fs::path mainLua = pluginDir / mainfileOf(pluginDir);

    lua_State* L = luaL_newstate();
    luaL_openlibs(L);

    // Prepend plugin directory to package.path as Plugin::addPluginToLuaPath() does
    lua_getglobal(L, "package");
    lua_getfield(L, -1, "path");
    const std::string newPath = (pluginDir / "?.lua").string() + ";" + lua_tostring(L, -1);
    lua_pop(L, 1);
    lua_pushstring(L, newPath.c_str());
    lua_setfield(L, -2, "path");
    lua_pop(L, 1);

    const std::string harness = R"LUA(
        _recorded = {}
        local function note(tag) _recorded[tag] = true end
        local pluginDir = [==[)LUA" +
                                pluginDir.string() + R"LUA(]==]

        -- Spy on io functions that open files or processes
        for _, name in ipairs({'open', 'input', 'output', 'lines', 'tmpfile'}) do
            io[name] = function() note('io.' .. name) return nil end
        end
        io.popen = function(cmd)
            note('io.popen')
            local fakeOut = 'Linux\n'
            if cmd:find('^command %-v ') then
                fakeOut = (_fakeCommandV and _fakeCommandV(cmd)) or ''
            end
            return { read = function() return fakeOut end, close = function() return true end }
        end

        -- Spy on os functions that touch files or run processes
        os.execute = function() note('os.execute') return true end
        os.remove = function() note('os.remove') return true end
        os.rename = function() note('os.rename') return true end
        os.tmpname = function() note('os.tmpname') return '/tmp/fake_tmp' end

        -- Spy on require to distinguish own-folder modules vs external modules
        local realRequire = require
        local realSearchpath = package.searchpath
        function require(mod)
            local found = realSearchpath(mod, pluginDir .. '/?.lua')
            if found then
                note('require:own:' .. mod)
                return realRequire(mod)
            end
            note('require:external:' .. mod)
            if _fakeModules and _fakeModules[mod] then
                return _fakeModules[mod]
            end
            error('module not found: ' .. mod)
        end

        _registered = {}
        app = {
            registerUi = function(t) _registered[#_registered + 1] = t; return { menuId = #_registered - 1 } end,
            openDialog = function(msg, buttons, cb)
                if cb and cb ~= '' and _G[cb] then _G[cb](2) end
            end,
            fileDialogSave = function(cb)
                if cb and cb ~= '' and _G[cb] then _G[cb]('/tmp/saved.png') end
            end,
            fileDialogOpen = function() end,
            export = function() note('app.export') end,
            glib_rename = function() note('app.glib_rename') return 1 end,
            openFile = function() note('app.openFile') return true end,
            getFolder = function() note('app.getFolder') return '/tmp' end,
            addImages = function(t)
                for _, img in ipairs(t.images or {}) do
                    if img.path then note('app.addImages:path') end
                    if img.data then note('app.addImages:data') end
                end
                return {}
            end,
            getImages = function() return { { data = 'raw', x = 0, y = 0, width = 10, height = 10, ref = {} } } end,
            getStrokes = function() return { { x = { 10, 20 }, y = { 10, 20 }, width = 2 } } end,
            getElementCount = function() return 1 end,
            getDocumentStructure = function()
                return {
                    currentPage = 1,
                    xoppFilename = '/tmp/doc.xopp',
                    pages = {
                        { pdfBackgroundPageNo = 1, pageTypeFormat = ':pdf', isAnnotated = true },
                        { pdfBackgroundPageNo = 1, pageTypeFormat = ':pdf', isAnnotated = true },
                    },
                }
            end,
            getPageLabel = function() return '1' end,
            changeBackgroundPdfPageNr = function() end,
            refreshPage = function() end,
            scrollToPage = function() end,
            deletePages = function() end,
            changeToolColor = function() end,
            setLayerVisibility = function() end,
            activateAction = function() end,
            setCurrentLayerName = function() end,
            addStrokes = function() end,
            setPageSize = function() end,
            changeActionState = function() end,
            clearSelection = function() end,
            addToSelection = function() end,
            setCurrentPage = function() end,
            setCurrentLayer = function() end,
            changeCurrentPageBackground = function() end,
        }
    )LUA";

    errorOut.clear();
    if (luaL_dostring(L, harness.c_str()) != LUA_OK || luaL_dofile(L, mainLua.string().c_str()) != LUA_OK ||
        luaL_dostring(L, extraLua.c_str()) != LUA_OK) {
        errorOut = lua_tostring(L, -1);
    }

    std::set<std::string> recorded;
    lua_getglobal(L, "_recorded");
    if (lua_istable(L, -1)) {
        lua_pushnil(L);
        while (lua_next(L, -2) != 0) {
            if (lua_isstring(L, -2)) {
                recorded.insert(lua_tostring(L, -2));
            }
            lua_pop(L, 1);
        }
    }
    lua_close(L);
    return recorded;
}

TEST(ShippedPluginsUsageTest, allShippedPluginsArePresent) {
    const fs::path pluginsDir = fs::path(PROJECT_SOURCE_DIR) / "plugins";
    std::set<std::string> dirs;
    for (const auto& entry: fs::directory_iterator(pluginsDir)) {
        if (entry.is_directory()) {
            dirs.insert(entry.path().filename().string());
        }
    }
    const std::set<std::string> expected = {
            "BeamerPresentation", "ColorCycle",      "DrawingTools",  "Example",           "Export",
            "FitToContent",       "Flashcards",      "Headings",      "HighlightPosition", "ImageActions",
            "LayerActions",       "QuickScreenshot", "SpaceForNotes", "ToggleGrid",
    };
    EXPECT_EQ(dirs, expected);
}

TEST(ShippedPluginsUsageTest, pluginsNeedingNoFilesOrProcesses) {
    struct Case {
        std::string name;
        std::string exercise;
        std::set<std::string> expected;
    };
    const std::vector<Case> cases = {
            {"BeamerPresentation", "initUi(); Beamer(2); Beamer(1); BeamerClean()", {}},
            {"ColorCycle", "initUi(); cycle(); cycle()", {}},
            {"Example", "initUi(); exampleCallback()", {"require:own:var_dump"}},
            {"FitToContent", "initUi(); fit_to_layer(); fit_to_selection()", {}},
            {"HighlightPosition", "initUi(); laser(); laser()", {}},
            {"LayerActions", "initUi(); clone(); hide(); add()", {}},
            {"SpaceForNotes", "initUi(); AddEmpty(0); AddEmpty(1)", {}},
            {"ToggleGrid", "initUi(); toggleGridPaper(); toggleGridPaper()", {}},
    };
    for (const auto& c: cases) {
        SCOPED_TRACE(c.name);
        std::string err;
        const auto got = probeShippedPlugin(c.name, c.exercise, err);
        EXPECT_EQ(err, "");
        EXPECT_EQ(got, c.expected);
    }
}

TEST(ShippedPluginsUsageTest, exportUsesAppExportOnly) {
    std::string err;
    const auto got = probeShippedPlugin("Export", "initUi(); exportPdf(); exportSvg(); exportPng()", err);
    EXPECT_EQ(err, "");
    EXPECT_EQ(got, (std::set<std::string>{"app.export"}));
}

/// The plugin takes the system from the folder separator: each test runs both ways, whatever system it is on
const std::string ON_LINUX = "package.config = '/' .. package.config:sub(2); ";
const std::string ON_WINDOWS = "package.config = '\\\\' .. package.config:sub(2); ";

TEST(ShippedPluginsUsageTest, quickScreenshotUsesNothingOnWindows) {
    std::string err;
    EXPECT_EQ(probeShippedPlugin("QuickScreenshot", ON_WINDOWS + "initUi(); Go()", err), std::set<std::string>{});
    EXPECT_EQ(err, "");
}

TEST(ShippedPluginsUsageTest, quickScreenshotUsesProcessesAndFiles) {
    std::string err;
    // Branch 1: maim + xclip present -> io.popen + os.execute
    const auto maimBranch = probeShippedPlugin(
            "QuickScreenshot", ON_LINUX + "_fakeCommandV = function() return '/usr/bin/tool' end; initUi(); Go()", err);
    EXPECT_EQ(err, "");
    EXPECT_EQ(maimBranch, (std::set<std::string>{"io.popen", "os.execute"}));

    // Branch 2: scrot fallback -> io.popen + os.tmpname + app.glib_rename, plus cancelled Save -> os.remove
    const auto scrotBranch = probeShippedPlugin(
            "QuickScreenshot",
            ON_LINUX + "_fakeCommandV = function(cmd) return cmd:find('scrot') and '/usr/bin/scrot' or '' end; "
                       "initUi(); Go(); Save('')",
            err);
    EXPECT_EQ(err, "");
    EXPECT_EQ(scrotBranch, (std::set<std::string>{"io.popen", "os.tmpname", "app.glib_rename", "os.remove"}));
}

TEST(ShippedPluginsUsageTest, imageActionsRequiresExternalVipsAndFfiAndUsesImageData) {
    std::string err;
    const std::string exercise = R"LUA(
        local fakeImg = {}
        function fakeImg:invert() return self end
        function fakeImg:colourspace() return self end
        function fakeImg:extract_band() return self end
        function fakeImg:cast() return self end
        function fakeImg:more() return self end
        function fakeImg:width() return 1 end
        function fakeImg:height() return 2 end
        function fakeImg:project() local s = { write_to_memory = function() return { [0] = 0, [1] = 0 } end } return s, s end
        function fakeImg:write_to_buffer() return 'png' end
        _fakeModules = {
            vips = { Image = { new_from_buffer = function() return fakeImg end } },
            ffi = { cast = function(_, d) return d end, typeof = function() end },
        }
        initUi()
        Cb(1)
        Split(9)
    )LUA";
    const auto got = probeShippedPlugin("ImageActions", exercise, err);
    EXPECT_EQ(err, "");
    EXPECT_EQ(got, (std::set<std::string>{"require:external:vips", "require:external:ffi", "app.addImages:data"}));
}

}  // namespace

#endif
