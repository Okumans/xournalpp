/*
 * Xournal++
 *
 * The Lua interface of the plugins: no call may lose data or end the application
 *
 * @license GNU GPLv2 or later
 */

#include <cmath>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "LuaApiFixture.h"

#ifdef ENABLE_PLUGINS

namespace {

using Lines = std::vector<std::string>;

constexpr const char* STROKE = "{ x = {10, 50}, y = {10, 10} }";

/// One call of each function which adds elements: a good one first, then one which is wrong
struct Batch {
    const char* name;
    std::string call;
};

std::vector<Batch> badBatches() {
    const std::string stroke = STROKE;
    const std::string spline = "{ coordinates = {10, 10, 20, 20, 30, 20, 40, 10} }";
    const std::string text = "{ text = 'a', x = 10, y = 10 }";
    const std::string link = "{ text = 'a', url = 'https://example.invalid', x = 10, y = 10 }";
    // An image which can be read, so that the first one would be added
    const std::string image = "{ path = imagePath }";
    return {
            {"addStrokes", "app.addStrokes{ strokes = { " + stroke + ", { x = {1, 2}, y = {1} } } }"},
            {"addSplines", "app.addSplines{ splines = { " + spline + ", { coordinates = {1, 2} } } }"},
            {"addTexts", "app.addTexts{ texts = { " + text + ", { x = 1, y = 1 } } }"},
            {"addLinks", "app.addLinks{ links = { " + link + ", { text = 'b', x = 1, y = 1 } } }"},
            {"addImages", "app.addImages{ images = { " + image + ", { } } }"},
            {"addStrokes option", "app.addStrokes{ strokes = { " + stroke + " }, allowUndoRedoAction = 'nonsense' }"},
            {"addSplines option", "app.addSplines{ splines = { " + spline + " }, allowUndoRedoAction = 'nonsense' }"},
            {"addTexts option", "app.addTexts{ texts = { " + text + " }, allowUndoRedoAction = 'nonsense' }"},
            {"addLinks option", "app.addLinks{ links = { " + link + " }, allowUndoRedoAction = 'nonsense' }"},
            {"addImages option", "app.addImages{ images = { " + image + " }, allowUndoRedoAction = 'nonsense' }"},
    };
}

/// A small PNG file, as a Lua statement defining imagePath
std::string writeImage(const fs::path& dir) {
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 8, 8);
    const fs::path file = dir / "image.png";
    cairo_surface_write_to_png(surface, file.string().c_str());
    cairo_surface_destroy(surface);
    return "local imagePath = [==[" + file.string() + "]==]\n";
}

TEST_F(LuaApiTest, anErrorValueWhichIsNotAStringDoesNotEndTheApplication) {
    TestPlugin& p = load("function run() error({}) end\n"
                         "function withName() error(setmetatable({}, {__tostring = function() return 'x' end})) end\n"
                         "function broken() error(setmetatable({}, {__tostring = function() error() end})) end\n"
                         "function nothing() error() end\n"
                         "function number() return nil + 1 end\n"
                         "function initUi() error({}) end");
    EXPECT_FALSE(p.call("run"));
    EXPECT_FALSE(p.call("withName"));
    EXPECT_FALSE(p.call("broken"));
    EXPECT_FALSE(p.call("nothing"));
    EXPECT_FALSE(p.call("number"));
    p.initUi();

    EXPECT_FALSE(load("error({})").valid());
}

/// Every function, called as a script would call it
constexpr const char* EVERY_CALL = R"LUA(
local calls = {
    getActionState = function() app.getActionState('zoom') end,
    changeActionState = function() app.changeActionState('tool-fill', true) end,
    activateAction = function() app.activateAction('delete') end,
    getPageLabel = function() app.getPageLabel(1) end,
    fileDialogSave = function() app.fileDialogSave('cb') end,
    fileDialogOpen = function() app.fileDialogOpen('cb', {}) end,
    changeToolColor = function() app.changeToolColor{ color = 0xff0000, selection = true } end,
    getColorPalette = function() app.getColorPalette() end,
    changeCurrentPageBackground = function() app.changeCurrentPageBackground('graph') end,
    changeBackgroundPdfPageNr = function() app.changeBackgroundPdfPageNr(1) end,
    getToolInfo = function() app.getToolInfo('pen') end,
    getToolInfoActive = function() app.getToolInfo('active') end,
    getToolInfoSelection = function() app.getToolInfo('selection') end,
    getFolder = function() app.getFolder('config') end,
    getDocumentStructure = function() app.getDocumentStructure() end,
    scrollToPage = function() app.scrollToPage(1) end,
    scrollToPos = function() app.scrollToPos(1, 1) end,
    getScrollPos = function() app.getScrollPos() end,
    setCurrentPage = function() app.setCurrentPage(1) end,
    setPageSize = function() app.setPageSize(100, 100) end,
    setCurrentLayer = function() app.setCurrentLayer(1) end,
    setLayerVisibility = function() app.setLayerVisibility(true) end,
    setCurrentLayerName = function() app.setCurrentLayerName('a') end,
    setBackgroundName = function() app.setBackgroundName('a') end,
    getDisplayDpi = function() app.getDisplayDpi() end,
    getZoom = function() app.getZoom() end,
    setZoom = function() app.setZoom(1) end,
    export = function() app.export{ outputFile = 'nowhere.unknown' } end,
    addStrokes = function() app.addStrokes{ strokes = { { x = {1, 2}, y = {1, 2} } } } end,
    addSplines = function() app.addSplines{ splines = { { coordinates = {1, 1, 2, 2, 3, 2, 4, 1} } } } end,
    addImages = function() app.addImages{ images = { { data = 'x' } } } end,
    addTexts = function() app.addTexts{ texts = { { text = 'a', x = 1, y = 1 } } } end,
    addLinks = function() app.addLinks{ links = { { text = 'a', url = 'b', x = 1, y = 1 } } } end,
    addToSelection = function() app.addToSelection({}) end,
    clearSelection = function() app.clearSelection() end,
    refreshPage = function() app.refreshPage() end,
    getStrokes = function() app.getStrokes('page') end,
    getImages = function() app.getImages('page') end,
    getTexts = function() app.getTexts('page') end,
    getLinks = function() app.getLinks('all') end,
    openFile = function() app.openFile('/does/not/exist.xopp', 1, true) end,
    registerPlaceholder = function() app.registerPlaceholder('a', 'b') end,
    setPlaceholderValue = function() app.setPlaceholderValue('a', 'b') end,
    getFonts = function() app.getFonts() end,
    getFont = function() app.getFont() end,
    setFont = function() app.setFont({ size = 12 }) end,
    registerUi = function() app.registerUi{ menu = 'a', callback = 'cb' } end,
    openDialog = function() app.openDialog('a', {'ok'}, 'cb') end,
}
local function every(when)
    local names = {}
    for name in pairs(calls) do names[#names + 1] = name end
    table.sort(names)
    for _, name in ipairs(names) do
        io.write(when, ' ', name, '\n')
        io.flush()
        report(when, name, pcall(calls[name]))
    end
end
every('load')
function initUi() every('initUi') end
)LUA";

TEST(LuaApiLoadTest, noCallAtLoadTimeOrInInitUiEndsTheApplication) {
    adw_init();
    GladeSearchpath paths;
    paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
    paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
    GtkApplication* app = gtk_application_new("com.github.xournalpp.LuaApiLoad", G_APPLICATION_NON_UNIQUE);
    ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));
    {
        auto control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        TestPlugin plugin(control.get(), EVERY_CALL);
        plugin.initUi();
        auto out = plugin.output();
        EXPECT_TRUE(plugin.valid());
        EXPECT_EQ(out.size(), 2u * 48u);
        for (const std::string& line: out) {
            if (line.find(" getStrokes ") != std::string::npos || line.find(" addStrokes ") != std::string::npos) {
                EXPECT_NE(line.find("false"), std::string::npos) << line;
                EXPECT_NE(line.find("window"), std::string::npos) << line;
            }
        }
        ToolFixture::pump();
    }
    g_object_unref(app);
}

/// A PDF of two pages of different sizes
fs::path writePdf(const fs::path& dir) {
    const fs::path file = dir / "two.pdf";
    cairo_surface_t* pdf = cairo_pdf_surface_create(file.string().c_str(), 595, 842);
    cairo_t* cr = cairo_create(pdf);
    cairo_show_page(cr);
    cairo_pdf_surface_set_size(pdf, 400, 300);
    cairo_show_page(cr);
    cairo_destroy(cr);
    cairo_surface_destroy(pdf);
    return file;
}

}  // namespace

#endif
