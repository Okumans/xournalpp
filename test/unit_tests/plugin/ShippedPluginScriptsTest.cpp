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

/// Stubs for Split() of ImageActions. `picture` says which rows are completely white.
const char* FAKE_PICTURE = R"lua(
    function split(picture)
        local sums = {}
        for row = 1, #picture do sums[row - 1] = picture:sub(row, row) == ' ' and 255 or 0 end
        local image = {}
        function image:colourspace() return self end
        function image:extract_band() return self end
        function image:cast() return self end
        function image:more() return self end
        function image:width() return 1 end
        function image:height() return #picture end
        function image:project() local s = { write_to_memory = function() return sums end } return s, s end
        function image:extract_area(x, y, w, h) return { write_to_buffer = function() return y .. '+' .. h end } end
        package.loaded.ffi = { cast = function(_, data) return data end, typeof = function() end }
        package.loaded.vips = { Image = { new_from_buffer = function() return image end } }
        local parts = {}
        app = {
            getImages = function() return { { data = 'whole', x = 0, y = 0, width = 1, height = #picture } } end,
            clearSelection = function() end, addToSelection = function() end, activateAction = function() end,
            addImages = function(t) for _, i in ipairs(t.images) do parts[#parts + 1] = i.data end end,
        }
        Split(10)  -- SPLIT_H of the menu is 10, SPLIT_V 9
        Split(9)
        return table.concat(parts, ' ', #parts // 2 + 1)
    end
)lua";

TEST(ShippedPluginScriptsTest, imageSplitKeepsAGapWhichIsNotTheLeadingMargin) {
    EXPECT_EQ(runWithPlugin("ImageActions", "",
                            (std::string(FAKE_PICTURE) +
                             // A space is a white row. The parts are given as "first row+number of rows"
                             "local function check(picture, expected)\n"
                             "  local got = split(picture)\n"
                             "  assert(got == expected, '[' .. picture .. '] -> ' .. got)\n"
                             "end\n"
                             "check('xx  xx', '0+3 3+3')\n"
                             "check('  xx  xx', '0+5 5+3')\n"
                             "check('    xx  xx  ', '0+7 7+5')\n"
                             "check('  xx', 'whole')\n")
                                    .c_str()),
              "");
}

/// Stubs for FitToContent. `strokes` of the `count` elements of the layer are strokes.
const char* FAKE_LAYER = R"lua(
    function fit(count, strokes)
        local done = {}
        local list = {}
        for i = 1, strokes do list[i] = { x = { 10, 20 }, y = { 10, 20 }, width = 2 } end
        app = {
            getStrokes = function() return list end,
            getElementCount = function() return count end,
            openDialog = function(message) done.message = message end,
            setLayerVisibility = function() done.changed = true end,
            activateAction = function() done.changed = true end,
            setCurrentLayerName = function() done.changed = true end,
            addStrokes = function() done.changed = true end,
            setPageSize = function() done.changed = true end,
        }
        fit_to_layer()
        return done
    end
)lua";

TEST(ShippedPluginScriptsTest, fitToContentSaysWhatItDoesNotMove) {
    EXPECT_EQ(runWithPlugin("FitToContent", "",
                            (std::string(FAKE_LAYER) +
                             "local none = fit(3, 0)\n"
                             "assert(not none.changed, 'changed the document without strokes')\n"
                             "assert(none.message, 'no message without strokes')\n"
                             "local all = fit(2, 2)\n"
                             "assert(all.changed and not all.message, 'all are strokes')\n"
                             "local some = fit(5, 2)\n"
                             "assert(some.changed, 'not fitted')\n"
                             "assert(some.message and some.message:find('3'), 'nothing said about the 3 others')\n")
                                    .c_str()),
              "");
}

}  // namespace

#endif
