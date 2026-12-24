/*
 * Xournal++
 *
 * Tests of the Lua code of plugins which come with the application, with the application's functions replaced.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include <string>

#include <config-features.h>
#include <config-test.h>
#include <gtest/gtest.h>

#include "filesystem.h"

#ifdef ENABLE_PLUGINS

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}

namespace {

/// Runs `before`, the main.lua of the plugin and then `after`. Returns the error, if any.
std::string runWithPlugin(const char* plugin, const char* before, const char* after) {
    lua_State* L = luaL_newstate();
    luaL_openlibs(L);
    const std::string main = (fs::path(PROJECT_SOURCE_DIR) / "plugins" / plugin / "main.lua").string();
    std::string error;
    if (luaL_dostring(L, before) != LUA_OK || luaL_dofile(L, main.c_str()) != LUA_OK ||
        luaL_dostring(L, after) != LUA_OK) {
        error = lua_tostring(L, -1);
    }
    lua_close(L);
    return error;
}

TEST(ShippedPluginScriptsTest, quickScreenshotKeepsNothingWhenTheDialogIsCancelled) {
    EXPECT_EQ(runWithPlugin("QuickScreenshot",
                            "removed, renamed = {}, 0\n"
                            "os.remove = function(f) removed[#removed + 1] = f end\n"
                            "app = { glib_rename = function() renamed = renamed + 1 return true end }\n",
                            // The dialog passes "" when it is cancelled
                            "TmpFilename = 'shot.png'\n"
                            "Save('')\n"
                            "assert(renamed == 0, 'renamed')\n"
                            "assert(removed[1] == 'shot.png', 'not removed')\n"
                            "Save('kept.png')\n"
                            "assert(renamed == 1 and #removed == 1)\n"),
              "");
}

TEST(ShippedPluginScriptsTest, exportKnowsTheStemOfAPathWithoutExtension) {
    EXPECT_EQ(runWithPlugin("Export",
                            "app = { getDocumentStructure = function() return { xoppFilename = name } end,\n"
                            "        export = function(t) exported = t.outputFile end }\n",
                            "for path, stem in pairs({\n"
                            "  ['/a/notes.xopp'] = '/a/notes', ['/a/two.dots.xopp'] = '/a/two.dots',\n"
                            "  ['/a/notes'] = '/a/notes', ['/a.b/notes'] = '/a.b/notes',\n"
                            "  ['C:\\\\a.b\\\\notes'] = 'C:\\\\a.b\\\\notes', ['/a/.hidden'] = '/a/.hidden' }) do\n"
                            "  name = path\n"
                            "  exportPdf()\n"
                            "  assert(exported == stem .. '_export.pdf', path .. ' -> ' .. exported)\n"
                            "end\n"),
              "");
}

}  // namespace

#endif
