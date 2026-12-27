/*
 * Xournal++
 *
 * GTK integration tests for the 11 shipped plugins: what each uses of io, os, require and app functions, and that each
 * works against a real Control and window.
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <adwaita.h>
#include <config-features.h>
#include <config-test.h>
#include <gtest/gtest.h>

#include "control/Control.h"
#include "control/ToolHandler.h"
#include "control/actions/ActionDatabase.h"
#include "control/commands/CommandRegistry.h"
#include "control/layer/LayerController.h"
#include "control/pages/PageController.h"
#include "control/settings/Settings.h"
#include "model/Document.h"
#include "model/PageType.h"
#include "model/XojPage.h"
#include "plugin/Plugin.h"

#include "DocumentEdit.h"
#include "InstalledPluginFixture.h"
#include "TempDir.h"

#ifdef ENABLE_PLUGINS

extern "C" {
#include <lua.h>
}

namespace {

class ShippedPluginsGtkTest: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        ToolFixture::setUp();
        destroyMessageDialogs();
        pump();
    }

    void TearDown() override {
        plugin.reset();
        destroyMessageDialogs();
        ToolFixture::tearDown();
    }

    Plugin& loadShipped(const std::string& name) {
        plugin.reset();
        const fs::path folder = fs::path(PROJECT_SOURCE_DIR) / "plugins" / name;
        plugin = std::make_unique<Plugin>(control.get(), name, folder);
        plugin->setEnabled(true);
        plugin->loadScript();
        EXPECT_TRUE(plugin->isValid()) << name << ": " << plugin->getLoadProblem();
        plugin->registerToolbar();
        pump();
        return *plugin;
    }

    size_t commandCountFor(const std::string& id) const {
        size_t count = 0;
        for (const Command* c: control->getCommands().getCommands()) {
            if (c->spec.group.id == id) {
                ++count;
            }
        }
        return count;
    }

    std::unique_ptr<Plugin> plugin;
};

TEST_F(ShippedPluginsGtkTest, allElevenShippedPluginsLoadAndInitializeUi) {
    const std::vector<std::pair<std::string, size_t>> expected = {
            {"BeamerPresentation", 3}, {"ColorCycle", 1},        {"Example", 1},       {"Export", 3},
            {"FitToContent", 2},       {"HighlightPosition", 1}, {"ImageActions", 10}, {"LayerActions", 3},
            {"QuickScreenshot", 1},    {"SpaceForNotes", 2},     {"ToggleGrid", 1},
    };
    for (const auto& [name, commands]: expected) {
        SCOPED_TRACE(name);
        Plugin& p = loadShipped(name);
        EXPECT_FALSE(p.getPermissions().isUnlisted()) << name << " must declare permissions= in plugin.ini";
        EXPECT_TRUE(p.getPermissions().unknownNames().empty()) << name;
        EXPECT_EQ(commandCountFor(name), commands);
        EXPECT_TRUE(messageDialogs().empty()) << name;
    }
}

TEST_F(ShippedPluginsGtkTest, colorCycleChangesToolColor) {
    Plugin& p = loadShipped("ColorCycle");
    choose(TOOL_PEN);
    ASSERT_TRUE(p.call("cycle"));
    const Color first = control->getToolHandler()->getColor();
    ASSERT_TRUE(p.call("cycle"));
    const Color second = control->getToolHandler()->getColor();
    EXPECT_NE(first, second);
}

TEST_F(ShippedPluginsGtkTest, exampleLoadsModuleFromOwnFolderAndAnswersDialog) {
    Plugin& p = loadShipped("Example");
    ASSERT_TRUE(p.call("exampleCallback"));
    pump();
    auto dialogs = messageDialogs();
    ASSERT_EQ(dialogs.size(), 1U);
    adw_message_dialog_response(ADW_MESSAGE_DIALOG(dialogs.front()), "1");
    pump();
    EXPECT_TRUE(messageDialogs().empty());
}

TEST_F(ShippedPluginsGtkTest, exportWritesPdfSvgAndPngFiles) {
    xoj::test::TempDir outDir;
    edit([&] { control->getDocument()->setFilepath(outDir / "notes.xopp"); });
    Plugin& p = loadShipped("Export");

    ASSERT_TRUE(p.call("exportPdf"));
    ASSERT_TRUE(p.call("exportSvg"));
    ASSERT_TRUE(p.call("exportPng"));
    pump();

    EXPECT_TRUE(fs::exists(outDir / "notes_export.pdf"));
    EXPECT_TRUE(fs::exists(outDir / "notes_export.svg") || fs::exists(outDir / "notes_export-1.svg"));
    EXPECT_TRUE(fs::exists(outDir / "notes_export.png") || fs::exists(outDir / "notes_export-1.png"));
}

TEST_F(ShippedPluginsGtkTest, fitToContentMovesStrokesAndResizesPage) {
    addStroke(120);
    Plugin& p = loadShipped("FitToContent");
    const size_t layersBefore = page->getLayerCount();
    ASSERT_TRUE(p.call("fit_to_layer"));
    pump();
    EXPECT_EQ(page->getLayerCount(), layersBefore + 1);
    EXPECT_EQ(control->getLayerController()->getCurrentLayerName(), "moved for fitting");
    EXPECT_LT(page->getWidth(), 595.0);
    EXPECT_TRUE(messageDialogs().empty());
}

TEST_F(ShippedPluginsGtkTest, highlightPositionTogglesActionState) {
    Plugin& p = loadShipped("HighlightPosition");
    const bool before = control->getSettings()->isHighlightPosition();
    ASSERT_TRUE(p.call("laser"));
    pump();
    EXPECT_TRUE(control->getSettings()->isHighlightPosition());
    ASSERT_TRUE(p.call("laser"));
    pump();
    EXPECT_FALSE(control->getSettings()->isHighlightPosition());
    control->getSettings()->setHighlightPosition(before);
}

TEST_F(ShippedPluginsGtkTest, layerActionsAddHideAndCloneViaDialogAnswer) {
    Plugin& p = loadShipped("LayerActions");
    // Second PDF page with an annotation so clone() asks via app.openDialog() and edits in proceedIf()
    auto secondPage = std::make_shared<XojPage>(595, 842);
    secondPage->setBackgroundPdfPageNr(xoj::test::writeTo(*secondPage), 0);
    control->getPageController().insertPage(secondPage, 1, false);
    pump();
    control->firePageSelected(size_t{1});
    pump();
    auto stroke = std::make_unique<Stroke>();
    stroke->addPoint(Point(10, 10));
    stroke->addPoint(Point(40, 40));
    secondPage->getSelectedLayer()->addElement(xoj::test::writeTo(*secondPage), std::move(stroke));

    control->firePageSelected(size_t{0});
    pump();
    ASSERT_TRUE(p.call("add"));
    pump();
    EXPECT_EQ(control->getDocument()->getPage(0)->getLayerCount(), 2U);

    ASSERT_TRUE(p.call("hide"));
    pump();
    EXPECT_FALSE(control->getDocument()->getPage(0)->isLayerVisible(2));

    ASSERT_TRUE(p.call("clone"));
    pump();
    auto dialogs = messageDialogs();
    ASSERT_EQ(dialogs.size(), 1U);
    adw_message_dialog_response(ADW_MESSAGE_DIALOG(dialogs.front()), "2");  // Proceed
    pump();
    EXPECT_TRUE(messageDialogs().empty());
    EXPECT_EQ(control->getDocument()->getPageCount(), 2U);
}

TEST_F(ShippedPluginsGtkTest, quickScreenshotDetectsOsAndMovesOrRemovesTempFiles) {
    xoj::test::TempDir tmp;
    Plugin& p = loadShipped("QuickScreenshot");

    const fs::path toRemove = tmp / "cancelled.png";
    std::ofstream(toRemove) << "png1";
    lua_State* L = p.getLuaState();
    lua_pushstring(L, toRemove.string().c_str());
    lua_setglobal(L, "TmpFilename");
    ASSERT_TRUE(p.call("Save", std::string("")));
    EXPECT_FALSE(fs::exists(toRemove));

    const fs::path source = tmp / "shot.png";
    const fs::path dest = tmp / "kept.png";
    std::ofstream(source) << "png2";
    lua_pushstring(L, source.string().c_str());
    lua_setglobal(L, "TmpFilename");
    ASSERT_TRUE(p.call("Save", dest.string()));
    EXPECT_FALSE(fs::exists(source));
    EXPECT_TRUE(fs::exists(dest));
}

TEST_F(ShippedPluginsGtkTest, spaceForNotesInsertsEmptyPages) {
    Plugin& p = loadShipped("SpaceForNotes");
    ASSERT_EQ(control->getDocument()->getPageCount(), 1U);
    ASSERT_TRUE(p.call("AddEmpty", ptrdiff_t{1}));  // m.FORCE
    pump();
    EXPECT_EQ(control->getDocument()->getPageCount(), 2U);
}

TEST_F(ShippedPluginsGtkTest, toggleGridSwitchesBackgroundAndSnapping) {
    Plugin& p = loadShipped("ToggleGrid");
    ASSERT_TRUE(p.call("toggleGridPaper"));
    pump();
    EXPECT_FALSE(control->getSettings()->isSnapGrid());
    EXPECT_EQ(page->getBackgroundType().format, PageTypeFormat::Plain);

    ASSERT_TRUE(p.call("toggleGridPaper"));
    pump();
    EXPECT_TRUE(control->getSettings()->isSnapGrid());
    EXPECT_EQ(page->getBackgroundType().format, PageTypeFormat::Graph);
}

}  // namespace

#endif
