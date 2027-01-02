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

#include "../PageViewTestPeer.h"
#include "../control/HeldExport.h"
#include "control/NavigationHistory.h"
#include "control/PageBackgroundChangeController.h"
#include "control/ScrollHandler.h"
#include "control/ToolHandler.h"  // for ToolHandler
#include "control/files/DocumentOpener.h"
#include "control/layer/LayerController.h"
#include "control/pages/PageController.h"
#include "model/DocumentListener.h"
#include "model/Text.h"
#include "model/XojPage.h"

#include "DocumentEdit.h"
#include "LuaApiFixture.h"

#ifdef ENABLE_PLUGINS

namespace {

using Lines = std::vector<std::string>;

constexpr const char* STROKE = "{ x = {10, 50}, y = {10, 10} }";

/// The user may export while a script does, but not both into one file
TEST_F(LuaApiTest, exportBesideAnExportOfTheUser) {
    const fs::path dir = fs::path(g_get_tmp_dir()) / ("xoj-lua-export-" + std::to_string(getpid()));
    fs::create_directories(dir);
    const auto exported = xoj::test::HeldExport::begin(control.get(), dir / "one.pdf");
    const auto said =
            run("report(pcall(app.export, { outputFile = [==[" + (dir / "one.pdf").string() +
                "]==] })) report(pcall(app.export, { outputFile = [==[" + (dir / "two.pdf").string() + "]==] }))");
    ASSERT_EQ(said.size(), 2U);
    EXPECT_NE(said[0].find("Another export is still writing this file"), std::string::npos) << said[0];
    EXPECT_EQ(said[1].substr(0, 4), "true");
    EXPECT_FALSE(fs::exists(dir / "one.pdf"));
    EXPECT_TRUE(fs::exists(dir / "two.pdf"));
    EXPECT_TRUE(control->getExports().isRunning());
    exported->end(xoj::exporting::ExportOutcome::Done);
    fs::remove_all(dir);
}

TEST_F(LuaApiTest, aTooShortStrokeIsSkippedAndTheRestAddedInOneUndoStep) {
    auto out = run(std::string("local r = app.addStrokes{ strokes = { ") + STROKE + ", { x = {1}, y = {1} }, " +
                   STROKE + " } }\n report(type(r), type(r) == 'table' and #r)");
    EXPECT_EQ(out, Lines{"table 2"});
    EXPECT_EQ(elementCount(), 2u);
    EXPECT_TRUE(changed());
    undo();
    EXPECT_EQ(elementCount(), 0u);
}

TEST_F(LuaApiTest, addStrokesWithNothingToAddChangesNothing) {
    run("app.addStrokes{ strokes = {} }\n app.addStrokes{ strokes = { { x = {1}, y = {1} } } }");
    EXPECT_FALSE(changed());
}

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

TEST_F(LuaApiTest, anErrorInABatchAddsNothing) {
    TestPlugin& images = load("");
    const std::string image = writeImage(images.dir);
    for (const Batch& batch: badBatches()) {
        SCOPED_TRACE(batch.name);
        auto out = run(image + "report(pcall(function() " + batch.call + " end))");
        ASSERT_EQ(out.size(), 1u);
        EXPECT_EQ(out[0].rfind("false ", 0), 0u) << out[0];
        EXPECT_EQ(elementCount(), 0u);
        EXPECT_FALSE(changed());
        EXPECT_FALSE(control->getWindow()->getXournal()->getSelection());
    }
}

TEST_F(LuaApiTest, aNumberWhichNoElementCanHaveAddsNothing) {
    // Finite, but more than a text can be laid out with: see Element::hasPlace()
    const std::string font = "font = { name = 'Sans', size = 1e8 }";
    for (const std::string& call: {
                 "app.addTexts{ texts = { { text = 'a', x = 1, y = 1 }, { text = 'b', x = 1, y = 1, " + font + " } } }",
                 std::string("app.addTexts{ texts = { { text = 'a', x = 1, y = 1, wrap = 1e8 } } }"),
                 "app.addLinks{ links = { { text = 'a', url = 'https://example.invalid', x = 1, y = 1, " + font +
                         " } } }",
         }) {
        SCOPED_TRACE(call);
        auto out = run("report(pcall(function() " + call + " end))");
        ASSERT_EQ(out.size(), 1u);
        EXPECT_EQ(out[0].substr(0, 5), "false") << out[0];
        EXPECT_EQ(elementCount(), 0u);
        EXPECT_FALSE(changed());
    }
}

TEST_F(LuaApiTest, validBatchesKeepTheirResults) {
    TestPlugin& images = load("");
    auto out = run(writeImage(images.dir) + R"(
        local s = app.addSplines{ splines = { { coordinates = {10, 10, 20, 20, 30, 20, 40, 10} } },
                                  allowUndoRedoAction = 'individual' }
        local t = app.addTexts{ texts = { { text = 'a', x = 10, y = 30 }, { text = 'b', x = 10, y = 60 } } }
        local l = app.addLinks{ links = { { text = 'c', url = 'https://example.invalid', x = 10, y = 90 } } }
        local i = app.addImages{ images = { { path = imagePath, x = 100, y = 100 },
                                            { path = '/does/not/exist.png' } } }
        report(#s, #t, #l, #i, type(s[1]), type(t[2]), type(l[1]), type(i[1]), type(i[2]))
    )");
    EXPECT_EQ(out, Lines{"1 2 1 2 userdata userdata userdata userdata string"});
    control->clearSelectionEndText();
    EXPECT_EQ(elementCount(), 5u);
    for (int step = 0; step < 4; step++) {
        ASSERT_TRUE(canUndo());
        undo();
    }
    EXPECT_EQ(elementCount(), 0u);
    EXPECT_FALSE(changed());
}

TEST_F(LuaApiTest, renamingALayerCanBeUndone) {
    run("app.setCurrentLayerName('Notes')");
    EXPECT_EQ(control->getLayerController()->getCurrentLayerName(), "Notes");
    EXPECT_TRUE(changed());
    ASSERT_TRUE(canUndo());
    undo();
    EXPECT_FALSE(page->getSelectedLayer()->hasName());
    EXPECT_FALSE(changed());

    run("app.setCurrentLayerName('Layer 1')");  // what it is called already
    EXPECT_FALSE(changed());
}

TEST_F(LuaApiTest, renamingTheBackgroundCanBeUndone) {
    run("app.setBackgroundName('Paper')");
    EXPECT_EQ(page->getBackgroundName(), "Paper");
    undo();
    EXPECT_FALSE(page->backgroundHasName());
}

TEST_F(LuaApiTest, deletePagesDeletesTheNamedPagesAsOneUndoStep) {
    for (size_t i = 1; i < 4; i++) {
        control->getPageBackgroundChangeController()->insertNewPage(i, false);
    }
    control->firePageSelected(size_t{2});
    const PageRef current = control->getCurrentPage();

    auto out = run("report(pcall(app.deletePages, {1, 2, 3, 4}))\n"
                   "report(pcall(app.deletePages, {5}))\n"
                   "report(pcall(app.deletePages, {'x'}))\n"
                   "app.deletePages({})\n"
                   "app.deletePages({4, 1, 4})");
    ASSERT_EQ(out.size(), 3u);
    for (const auto& line: out) {
        EXPECT_EQ(line.rfind("false ", 0), 0u) << line;
    }
    EXPECT_EQ(control->getDocument()->getPageCount(), 2u);
    EXPECT_EQ(control->getCurrentPage(), current);
    undo();
    EXPECT_EQ(control->getDocument()->getPageCount(), 4u);
}

TEST_F(LuaApiTest, addToSelectionWithASelectionOnAnotherPage) {
    control->getPageBackgroundChangeController()->insertNewPage(1, false);
    run("app.setCurrentPage(1)\n"
        "local a = app.addStrokes{ strokes = { { x = {10, 50}, y = {10, 10} } } }\n"
        "app.addToSelection(a)\n"
        "app.setCurrentPage(2)\n"
        "local b = app.addStrokes{ strokes = { { x = {10, 50}, y = {20, 20} } } }\n"
        "app.addToSelection(b)");
    auto* selection = xournal->getSelection();
    ASSERT_TRUE(selection);
    const PageRef second = control->getDocument()->getPage(1);
    EXPECT_EQ(selection->getSourcePage(), second);
    EXPECT_EQ(selection->getElementsView().size(), 1u);
    EXPECT_EQ(elementCount(), 1u);  // the stroke of the first page is back on it
    control->clearSelectionEndText();
    EXPECT_EQ(elementCount(), 1u);
    EXPECT_EQ(second->getSelectedLayer()->getElementsView().size(), 1u);
}

TEST_F(LuaApiTest, addToSelectionWithNothingToAddMakesNoSelection) {
    addStroke(100);
    run("app.addToSelection({})");
    EXPECT_FALSE(xournal->getSelection());
}

TEST_F(LuaApiTest, anImageBeyondThePageKeepsItsSize) {
    TestPlugin& images = load("");
    run(writeImage(images.dir) +
        "app.addImages{ images = { { path = imagePath, x = 700, y = 100 }, { path = imagePath, x = 100, y = 900 } } }");
    control->clearSelectionEndText();
    ASSERT_EQ(elementCount(), 2u);
    for (const auto* e: page->getSelectedLayer()->getElementsView()) {
        const auto box = e->getBoundingBox();
        EXPECT_NEAR(box.width, 8, 0.1);
        EXPECT_NEAR(box.height, 8, 0.1);
    }
}

TEST_F(LuaApiTest, aLayerNumberBeyondTheRangeOfIntIsNamedInTheError) {
    auto out = run("report(select(2, pcall(app.setCurrentLayer, 4294967301)))");
    ASSERT_EQ(out.size(), 1u);
    EXPECT_NE(out[0].find("No layer with layer ID 4294967301"), std::string::npos) << out[0];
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
    deletePages = function() app.deletePages({1}) end,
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
    getElementCount = function() app.getElementCount('page') end,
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
    glib_rename = function() app.glib_rename('/does/not/exist', '/does/not/exist/either') end,
    getFilePath = function() app.getFilePath() end,
    saveAs = function() app.saveAs() end,
    msgbox = function() app.msgbox() end,
    uiAction = function() app.uiAction() end,
    sidebarAction = function() app.sidebarAction() end,
    layerAction = function() app.layerAction() end,
    getSidebarPageNo = function() app.getSidebarPageNo() end,
    setSidebarPageNo = function() app.setSidebarPageNo() end,
    showFloatingToolbox = function() app.showFloatingToolbox() end,
}
-- A function of `app` which this list does not call: a new one belongs here
for name, value in pairs(app) do
    if type(value) == 'function' and not calls[name] then report('not called', name) end
end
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
        EXPECT_EQ(out.size(), 2u * 60u);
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

TEST_F(LuaApiTest, theFunctionsOfOtherVersionsSayWhatToUseInstead) {
    const std::vector<std::pair<std::string, std::string>> missing = {
            {"getFilePath", "app.fileDialogOpen()"},
            {"saveAs", "app.fileDialogSave()"},
            {"msgbox", "app.openDialog()"},
            {"uiAction", "app.activateAction()"},
            {"sidebarAction", "app.activateAction()"},
            {"layerAction", "app.activateAction()"},
            {"getSidebarPageNo", "nothing to use instead"},
            {"setSidebarPageNo", "nothing to use instead"},
            {"showFloatingToolbox", "nothing to use instead"},
    };
    for (const auto& [name, instead]: missing) {
        SCOPED_TRACE(name);
        auto out = run("report(pcall(function() app." + name + "('x') end))");
        ASSERT_EQ(out.size(), 1u);
        EXPECT_EQ(out[0].rfind("false ", 0), 0u) << out[0];
        EXPECT_NE(out[0].find("app." + name + "()"), std::string::npos) << out[0];
        EXPECT_NE(out[0].find(instead), std::string::npos) << out[0];
        EXPECT_NE(out[0].find("main.lua:"), std::string::npos) << out[0];
    }
}

TEST_F(LuaApiTest, theModuleXojTellsTheVersionOfTheInterface) {
    auto out = run("report(xoj.apiVersion, require('xoj') == xoj, math.type(xoj.apiVersion))");
    EXPECT_EQ(out, Lines{"2 true integer"});
}

TEST_F(LuaApiTest, aPluginForAVersionWhichExistsIsLoaded) {
    for (const char* ini: {"", "api=1\n", "api=2\n"}) {
        SCOPED_TRACE(ini);
        TestPlugin& p = load("function run() report('ran') end", ini);
        EXPECT_TRUE(p.valid());
        EXPECT_EQ(p.loadProblem(), "");
        EXPECT_TRUE(p.call("run"));
        EXPECT_EQ(p.output(), Lines{"ran"});
    }
}

TEST_F(LuaApiTest, aPluginForAnotherVersionIsNotLoadedAndTheMessageNamesIt) {
    for (const std::string api: {"3", "0", "-1", "two", "1.5", ""}) {
        SCOPED_TRACE(api);
        TestPlugin& p = load("report('loaded')\nfunction run() report('ran') end", "api=" + api + "\n");
        EXPECT_FALSE(p.valid());
        EXPECT_NE(p.loadProblem().find("\"test\""), std::string::npos) << p.loadProblem();
        EXPECT_NE(p.loadProblem().find(api), std::string::npos) << p.loadProblem();
        EXPECT_FALSE(p.call("run"));
        EXPECT_EQ(p.output(), Lines{});
    }
}

TEST_F(LuaApiTest, getElementCountCountsEveryKind) {
    addStroke(100);
    auto text = std::make_unique<Text>();
    text->setText("a");
    page->getSelectedLayer()->addElement(xoj::test::writeTo(*page->getSelectedLayer()), std::move(text));
    EXPECT_EQ(run("report(app.getElementCount('layer'))\n report(app.getElementCount('all'))"),
              (std::vector<std::string>{"2", "2"}));
}

TEST_F(LuaApiTest, wrongArgumentsAreErrors) {
    const std::vector<std::string> calls = {
            "app.addToSelection()",
            "app.addToSelection(1)",
            "app.fileDialogOpen('cb', {true})",
            "app.fileDialogOpen('cb', {{}})",
            "app.fileDialogOpen('cb')",
            "app.changeActionState('tool-pen-size', 999)",
            "app.changeActionState('tool-pen-size', app.C.ToolSize_none)",
            "app.changeActionState('tool-eraser-type', 999)",
            "app.changeActionState('tool-eraser-size', -1)",
            "app.changeActionState('tool-highlighter-size', 999)",
            "app.changeActionState('tool-size', 999)",
            "app.changeActionState('select-tool', 999)",
            "app.changeActionState('select-tool', app.C.Tool_none)",
            "app.changeActionState('tool-text-alignment', 99)",
            "app.activateAction('arrange-selection-order', 999)",
            "app.changeActionState('zoom', 0/0)",
            "app.changeActionState('zoom', 1/0)",
            "app.changeActionState('set-columns-or-rows', 0)",
            "app.changeActionState('paired-pages-offset', -1)",
            "app.changeActionState('paired-pages-offset', 1 << 40)",
    };
    for (const auto& call: calls) {
        SCOPED_TRACE(call);
        auto out = run("report(pcall(function() " + call +
                       " end))\n app.getToolInfo('pen')\n"
                       " app.getToolInfo('eraser')\n app.getToolInfo('highlighter')\n app.getToolInfo('active')");
        ASSERT_EQ(out.size(), 1u);
        EXPECT_EQ(out[0].rfind("false ", 0), 0u) << out[0];
    }
    EXPECT_EQ(elementCount(), 0u);
}

/// The same states can be set by anyone on the session bus
TEST_F(LuaApiTest, anActionStateOutOfRangeFromOutsideIsIgnored) {
    auto* group = G_ACTION_GROUP(control->getGtkWindow());
    auto* toolHandler = control->getToolHandler();
    const ToolSize size = toolHandler->getPenSize();
    const ToolType tool = toolHandler->getToolType();
    g_action_group_change_action_state(group, "tool-pen-size", g_variant_new_uint64(999));
    g_action_group_activate_action(group, "tool-eraser-size", g_variant_new_uint64(999));
    g_action_group_change_action_state(group, "select-tool", g_variant_new_uint64(999));
    g_action_group_change_action_state(group, "select-tool", g_variant_new_uint64(G_MAXUINT64));
    g_action_group_change_action_state(group, "zoom", g_variant_new_double(NAN));
    pump();
    EXPECT_EQ(toolHandler->getPenSize(), size);
    EXPECT_LT(toolHandler->getEraserSize(), TOOL_SIZE_NONE);
    EXPECT_EQ(toolHandler->getToolType(), tool);
    EXPECT_TRUE(std::isfinite(control->getZoomControl()->getZoom()));

    g_action_group_change_action_state(group, "tool-pen-size", g_variant_new_uint64(TOOL_SIZE_THICK));
    EXPECT_EQ(toolHandler->getPenSize(), TOOL_SIZE_THICK);
}

TEST_F(LuaApiTest, numbersWhichCannotBeAreRefused) {
    const std::vector<std::string> calls = {
            "app.addStrokes{ strokes = { { x = {0/0, 1}, y = {1, 2} } } }",
            "app.addStrokes{ strokes = { { x = {1, 2}, y = {1, 1/0} } } }",
            "app.addStrokes{ strokes = { { x = {1, 2}, y = {1, 'a'} } } }",
            "app.addStrokes{ strokes = { { x = {1, 2}, y = {1, 2}, pressure = {1, -3} } } }",
            "app.addStrokes{ strokes = { { x = {1, 2}, y = {1, 2}, pressure = {1, 0/0} } } }",
            "app.addStrokes{ strokes = { { x = {1, 2}, y = {1, 2}, width = -1 } } }",
            "app.addStrokes{ strokes = { { x = {1, 2}, y = {1, 2}, width = 0/0 } } }",
            "app.addStrokes{ strokes = { { x = {1, 2}, y = {1, 2}, color = -1 } } }",
            "app.addStrokes{ strokes = { { x = {1, 2}, y = {1, 2}, fill = 256 } } }",
            "app.addStrokes{ strokes = { { x = {1, 2}, y = {1, 2}, fill = -2 } } }",
            "app.addSplines{ splines = { { coordinates = {1, 1, 2, 2, 3, 2, 4, 1}, width = -1 } } }",
            "app.addTexts{ texts = { { text = 'a', x = 0/0, y = 1 } } }",
            "app.addTexts{ texts = { { text = 'a', x = 1, y = 1, font = { size = -5 } } } }",
            "app.addTexts{ texts = { { text = 'a', x = 1, y = 1, wrap = -5 } } }",
            "app.addLinks{ links = { { text = 'a', url = 'b', x = 1/0, y = 1 } } }",
            "app.addLinks{ links = { { text = 'a', url = 'b', x = 1, y = 1, alignment = 99 } } }",
            "app.addLinks{ links = { { text = 'a', url = 'b', x = 1, y = 1, font = { size = 0 } } } }",
            "app.addImages{ images = { { data = 'x', x = 0/0 } } }",
            "app.addImages{ images = { { data = 'x', scale = 1/0 } } }",
            "app.setPageSize(1/0, 100)",
            "app.setPageSize(100, 0/0)",
            "app.setZoom(-1)",
            "app.setZoom(0/0)",
            "app.scrollToPos(0/0, 1)",
            "app.addSplines{ splines = { { coordinates = {1/0, 1, 2, 2, 3, 2, 4, 1} } } }",
            "app.addSplines{ splines = { { coordinates = {1e308, 1, -1e308, 2, 3, 2, 4, 1} } } }",
    };
    const double width = page->getWidth();
    const double zoom = control->getZoomControl()->getZoom();
    for (const auto& call: calls) {
        SCOPED_TRACE(call);
        auto out = run("report(pcall(function() " + call + " end))");
        ASSERT_EQ(out.size(), 1u);
        EXPECT_EQ(out[0].rfind("false ", 0), 0u) << out[0];
    }
    EXPECT_EQ(elementCount(), 0u);
    EXPECT_FALSE(changed());
    EXPECT_EQ(page->getWidth(), width);
    EXPECT_EQ(control->getZoomControl()->getZoom(), zoom);
}

/// What getStrokes returns can be added again, with the pressure of the last point, which has none
TEST_F(LuaApiTest, strokesWithPressureCanBeAddedAgain) {
    auto out = run("app.addStrokes{ strokes = { { x = {-5, 10, 20}, y = {1, 2, 3}, pressure = {1, 2, -1},"
                   " fill = -1, width = 2 } } }\n"
                   "local s = app.getStrokes('layer')\n app.addStrokes{ strokes = s }\n report(#s)");
    EXPECT_EQ(out, Lines{"1"});
    EXPECT_EQ(elementCount(), 2u);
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

TEST_F(LuaApiTest, theBackgroundNameAndPdfPageCanBeUndone) {
    TestPlugin& p = load("function name() app.setBackgroundName('other') end\n"
                         "function pdfPage() app.changeBackgroundPdfPageNr(2, false) end");
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(writePdf(p.dir), false, -1, [](bool) {});
    pump();
    page = control->getDocument()->getPage(0);
    ASSERT_FALSE(changed());
    const std::string oldName = page->getBackgroundName();

    EXPECT_TRUE(p.call("name"));
    EXPECT_EQ(page->getBackgroundName(), "other");
    EXPECT_TRUE(changed());
    undo();
    EXPECT_EQ(page->getBackgroundName(), oldName);
    EXPECT_FALSE(changed());

    EXPECT_TRUE(p.call("pdfPage"));
    pump();
    EXPECT_EQ(page->getPdfPageNr(), 1u);
    EXPECT_EQ(page->getWidth(), 400);
    EXPECT_TRUE(changed());
    undo();
    EXPECT_EQ(page->getPdfPageNr(), 0u);
    EXPECT_EQ(page->getWidth(), 595);
    EXPECT_FALSE(changed());
}

TEST_F(LuaApiTest, openFileSaysWhenItFails) {
    auto out = run("report(app.openFile(app.getFolder('data') .. '/missing.xopp', 1, true))\n"
                   "report(app.openFile('', 1, true))");
    EXPECT_EQ(out, (Lines{"false", "false"}));
}

TEST_F(LuaApiTest, glibRenameRefusesNil) {
    auto out = run("report((pcall(app.glib_rename, nil, nil)))\n report((pcall(app.glib_rename, 'a', nil)))");
    EXPECT_EQ(out, (Lines{"false", "false"}));
}

/// Two same-sized PDF pages with distinct colours so a stale canvas buffer is directly visible
fs::path writeSameSizeColoredPdf(const fs::path& dir) {
    const fs::path file = dir / "same-size.pdf";
    cairo_surface_t* pdf = cairo_pdf_surface_create(file.string().c_str(), 200, 200);
    cairo_t* cr = cairo_create(pdf);
    cairo_set_source_rgb(cr, 1.0, 0.0, 0.0);
    cairo_paint(cr);
    cairo_show_page(cr);
    cairo_set_source_rgb(cr, 0.0, 0.0, 1.0);
    cairo_paint(cr);
    cairo_show_page(cr);
    cairo_destroy(cr);
    cairo_surface_destroy(pdf);
    return file;
}

uint32_t centerPixel(XojPageView* view) {
    cairo_surface_t* s = PageViewTestPeer::buffer(view);
    if (!s) {
        return 0;
    }
    cairo_surface_flush(s);
    const int w = cairo_image_surface_get_width(s);
    const int h = cairo_image_surface_get_height(s);
    const int stride = cairo_image_surface_get_stride(s);
    const unsigned char* data = cairo_image_surface_get_data(s);
    if (!data || w <= 0 || h <= 0) {
        return 0;
    }
    const auto* row = reinterpret_cast<const uint32_t*>(data + (h / 2) * stride);
    return row[w / 2] & 0x00FFFFFFU;
}

bool waitForCondition(const std::function<bool()>& cond) {
    const gint64 end = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
    while (!cond() && g_get_monotonic_time() < end) {
        while (g_main_context_iteration(nullptr, false)) {}
        g_usleep(5000);
    }
    return cond();
}

TEST_F(LuaApiTest, changeBackgroundPdfPageNrSameSizeNotifiesViewsAndRerenders) {
    TestPlugin& p = load("function toPage2() app.changeBackgroundPdfPageNr(2, false) end");
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(writeSameSizeColoredPdf(p.dir), false, -1,
                                                                         [](bool) {});
    pump();
    view = xournal->getViewFor(0);
    ASSERT_NE(view, nullptr);
    view->rerenderPage();
    ASSERT_TRUE(waitForCondition([this] { return centerPixel(view) == 0xFF0000U; })) << std::hex << centerPixel(view);

    struct CountingListener: DocumentListener {
        size_t pageChangedCount = 0;
        size_t lastPage = npos;
        void pageChanged(size_t pageNr) override {
            ++pageChangedCount;
            lastPage = pageNr;
        }
    } listener;
    listener.registerListener(control.get());

    EXPECT_TRUE(p.call("toPage2"));
    EXPECT_EQ(listener.pageChangedCount, 1u);
    EXPECT_EQ(listener.lastPage, 0u);
    EXPECT_TRUE(waitForCondition([this] { return centerPixel(view) == 0x0000FFU; }))
            << "canvas still shows old PDF page pixel: 0x" << std::hex << centerPixel(view);
}

/// Pages, on the first of which the user is
class LuaScrollTest: public LuaApiTest {
protected:
    void SetUp() override {
        LuaApiTest::SetUp();
        for (size_t i = 1; i < 4; ++i) {
            control->getPageController().insertPage(std::make_shared<XojPage>(595, 842), i, false);
        }
        control->getScrollHandler()->scrollToPage(size_t{0});
        pump();
        control->getNavigationHistory()->reset();
    }
    size_t page() const { return control->getCurrentPageNo(); }
    /// The places which "Back" leads to, going there
    std::vector<size_t> back() {
        std::vector<size_t> places;
        while (control->getNavigationHistory()->canNavigate(-1)) {
            control->getNavigationHistory()->navigate(-1);
            pump();
            places.push_back(page());
        }
        return places;
    }
};

TEST_F(LuaScrollTest, aCommandWhichScrollsLeavesOnePlaceForBack) {
    TestPlugin& p = load("function far() app.scrollToPage(3) end\n"
                         "function tour() for i = 1, 40 do app.scrollToPage(i % 4 + 1) end end");
    ASSERT_TRUE(p.call("far"));
    pump();
    ASSERT_EQ(page(), 2u);
    EXPECT_EQ(back(), std::vector<size_t>{0});

    control->getNavigationHistory()->reset();
    ASSERT_TRUE(p.call("tour"));
    pump();
    EXPECT_EQ(back(), std::vector<size_t>{0}) << "not one for each step";
}

TEST_F(LuaScrollTest, noPlaceWithoutAnotherPageOrAnActionOfTheUser) {
    TestPlugin& p = load("app.scrollToPage(2)\nfunction stay() app.scrollToPage(2) end");
    pump();
    ASSERT_EQ(page(), 1u) << "while the plugin was loaded";
    EXPECT_EQ(back(), std::vector<size_t>{});
    ASSERT_TRUE(p.call("stay"));
    pump();
    EXPECT_EQ(back(), std::vector<size_t>{});
}

}  // namespace

#endif
