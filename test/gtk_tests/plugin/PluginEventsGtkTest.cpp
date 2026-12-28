/*
 * Xournal++
 *
 * xoj.events: what a plugin is told, and what becomes of a function which misbehaves
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../gui/SidebarGtkFixture.h"
#include "control/Control.h"
#include "control/PageBackgroundChangeController.h"
#include "control/events/AppEvents.h"
#include "control/files/DocumentOpener.h"
#include "control/files/DocumentSaver.h"
#include "control/pages/PageController.h"
#include "undo/ElementSteps.h"
#include "undo/UndoRedoHandler.h"

#include "DocumentEdit.h"
#include "InstalledPluginFixture.h"
#include "LuaApiFixture.h"

#ifdef ENABLE_PLUGINS

namespace {

using Strings = std::vector<std::string>;

class PluginEventsTest: public LuaApiTest {
protected:
    void SetUp() override {
        LuaApiTest::SetUp();
        destroyMessageDialogs();
        pump();  // what opening the document noted
    }
    void TearDown() override {
        destroyMessageDialogs();
        LuaApiTest::TearDown();
    }

    /// An edit of the user with an undo step
    void userEdit() {
        auto stroke = std::make_unique<Stroke>();
        stroke->addPoint(Point(100, 100));
        stroke->addPoint(Point(200, 100));
        xoj::undo::insertAsStep(*control->getDocument(), *control->getUndoRedoHandler(), page,
                                *page->getSelectedLayer(), std::move(stroke));
    }
};

TEST_F(PluginEventsTest, pagesEditedNamesPagesRevisionsAndOrigin) {
    auto& p = load(R"LUA(
        xoj.events.on("pagesEdited", function(c)
            for _, p in ipairs(c.pages) do report(p.page, p.revision > 0, '[' .. c.origin .. ']') end
        end))LUA");
    userEdit();
    EXPECT_TRUE(p.output().empty()) << "not at once";
    pump();
    EXPECT_EQ(p.output(), Strings{"1 true []"});
}

TEST_F(PluginEventsTest, leavesOutADeletedPage) {
    auto& p = load(R"LUA(
        xoj.events.on("pagesEdited", function(c) report('pages', #c.pages) end)
        xoj.events.on("pageListChanged", function(c) report('list', c.pageCount) end))LUA");
    control->getPageBackgroundChangeController()->insertNewPage(1, false);
    control->getPageController().deletePages(control->getPageController().selectedPages());
    control->getPageBackgroundChangeController()->insertNewPage(1, false);
    pump();
    const PageRef second = control->getDocument()->getPage(1);
    control->getEvents().noteEdited(second);
    control->firePageSelected(size_t{1});
    control->getPageController().deletePages(control->getPageController().selectedPages());
    pump();
    const auto lines = p.output();
    EXPECT_EQ(lines.back(), "list 1");
}

TEST_F(PluginEventsTest, tellsTheOtherKinds) {
    auto& p = load(R"LUA(
        for _, name in ipairs{"documentReplaced", "selectionChanged", "currentPageChanged", "toolChanged", "saved"} do
            xoj.events.on(name, function(c) report(name, c.page or c.pageCount or '') end)
        end)LUA");
    control->getPageBackgroundChangeController()->insertNewPage(1, false);
    choose(TOOL_ERASER);
    control->firePageSelected(size_t{1});
    pump();
    auto has = [&](const std::string& line) {
        const auto lines = p.output();
        return std::count(lines.begin(), lines.end(), line) > 0;
    };
    EXPECT_TRUE(has("toolChanged "));
    EXPECT_TRUE(has("currentPageChanged 2"));

    addStroke(100);
    control->firePageSelected(size_t{0});
    control->selectAllOnPage();
    pump();
    EXPECT_TRUE(has("selectionChanged "));

    control->clearSelection();
    edit([&] { control->getDocument()->setFilepath(pdfPath.parent_path() / "xoj-events-saved.xopp"); });
    control->getDocumentSaver().resetSavedStatus(control->getUndoRedoHandler()->captureState());
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(pdfPath, false, -1, [](bool) {});
    pump();
    EXPECT_TRUE(has("saved "));
    EXPECT_TRUE(has("documentReplaced 1"));
}

TEST_F(PluginEventsTest, anUnknownEventIsAnError) {
    EXPECT_EQ(run("local ok, e = pcall(xoj.events.on, 'nothing', function() end) report(ok, e:match('no event'))"),
              Strings{"false no event"});
}

TEST_F(PluginEventsTest, aHandlerWhichEditsIsHeardAgainAndStoppedAfterEightRounds) {
    auto& p = load(R"LUA(
        xoj.events.on("pagesEdited", function(c)
            report('[' .. c.origin .. ']')
            app.addStrokes{strokes = {{x = {1, 2}, y = {1, 2}}}, allowUndoRedoAction = 'grouped'}
        end))LUA");
    userEdit();
    pump();
    Strings expected{"[]"};
    expected.resize(8, "[test]");
    EXPECT_EQ(p.output(), expected);
    EXPECT_EQ(messageDialogs().size(), 1U) << "the user is told";
    userEdit();
    pump();
    EXPECT_EQ(p.output().size(), 8U) << "stays off";
}

TEST_F(PluginEventsTest, anEditWithoutUndoStepIsAnEditToo) {
    auto& p = load(R"LUA(
        local done = false
        xoj.events.on("pagesEdited", function(c)
            report('[' .. c.origin .. ']')
            if not done then
                done = true
                app.addStrokes{strokes = {{x = {1, 2}, y = {1, 2}}}, allowUndoRedoAction = 'none'}
            end
        end))LUA");
    userEdit();
    pump();
    EXPECT_EQ(p.output(), (Strings{"[]", "[test]"}));
}

TEST_F(PluginEventsTest, aHandlerCanRemoveItselfAndAnother) {
    auto& p = load(R"LUA(
        local a, b
        a = xoj.events.on("toolChanged", function() report('a'); a:remove(); b:remove(); a:remove() end)
        b = xoj.events.on("toolChanged", function() report('b') end)
        xoj.events.on("toolChanged", function() report('c') end))LUA");
    choose(TOOL_ERASER);
    choose(TOOL_PEN);
    EXPECT_EQ(p.output(), (Strings{"a", "c", "c"}));
}

TEST_F(PluginEventsTest, aFailingHandlerIsReportedOnceAndSwitchedOffAfterThreeFailuresInARow) {
    auto& p = load(R"LUA(
        local n = 0
        xoj.events.on("toolChanged", function()
            n = n + 1
            report(n)
            if n ~= 3 then error('broken') end
        end))LUA");
    for (int i = 0; i < 8; ++i) {
        choose(i % 2 ? TOOL_PEN : TOOL_ERASER);
    }
    // 1 and 2 fail, 3 works, then three failures in a row
    EXPECT_EQ(p.output(), (Strings{"1", "2", "3", "4", "5", "6"}));
    EXPECT_EQ(messageDialogs().size(), 1U) << "the same error is not shown again";
}

TEST_F(PluginEventsTest, aHandlerWhichUsesUpItsTimeIsStopped) {
    auto& p = load(R"LUA(
        xoj.events.on("toolChanged", function() report('start') while true do end end))LUA");
    const gint64 before = g_get_monotonic_time();
    for (int i = 0; i < 4; ++i) {
        choose(i % 2 ? TOOL_PEN : TOOL_ERASER);
    }
    EXPECT_EQ(p.output().size(), 3U);
    EXPECT_LT(g_get_monotonic_time() - before, 5 * G_USEC_PER_SEC);
}

TEST_F(PluginEventsTest, aDocumentOfFiveHundredPagesIsToldInGroups) {
    for (int i = 1; i < 500; ++i) {
        control->getDocument()->addPage(xoj::test::writeTo(*control->getDocument()),
                                        std::make_shared<XojPage>(100, 100));
    }
    auto& p = load(R"LUA(
        xoj.events.on("pagesEdited", function(c) report(#c.pages) end))LUA");
    for (size_t i = 0; i < 500; ++i) {
        control->getEvents().noteEdited(control->getDocument()->getPage(i));
    }
    pump();
    EXPECT_EQ(p.output(), Strings(25, "20"));
}

TEST_F(PluginEventsTest, nothingIsToldWhileTheApplicationIsBlocked) {
    auto& p = load(R"LUA(xoj.events.on("toolChanged", function() report('told') end))LUA");
    control->block("job");
    control->getEvents().note(xoj::events::Event::TOOL);
    pump();
    EXPECT_TRUE(p.output().empty());
    control->unblock("job");
    pump();
    EXPECT_EQ(p.output(), Strings{"told"});
}

TEST_F(PluginEventsTest, nothingIsToldAfterThePluginIsGone) {
    load(R"LUA(xoj.events.on("toolChanged", function() error('gone') end))LUA");
    control->getEvents().note(xoj::events::Event::TOOL);
    plugins.clear();
    pump();
    EXPECT_TRUE(messageDialogs().empty());
}

class PluginEventsLifeTest: public InstalledPluginTest {};

TEST_F(PluginEventsLifeTest, aHandlerCanSwitchItsPluginOffOrLoadItAgain) {
    install(R"LUA(
        report('loaded')
        xoj.events.on("toolChanged", function() report('told') xoj.plugin.reload() end)
        xoj.events.on("saved", function() report('saved') xoj.plugin.disable() end))LUA");
    pump();  // what the start noted
    const size_t before = output().size();
    choose(TOOL_ERASER);
    choose(TOOL_PEN);
    const Lines all = output();
    EXPECT_EQ(Lines(all.begin() + before, all.end()), (Lines{"told", "loaded", "told", "loaded"}));
    control->getEvents().note(xoj::events::Event::SAVED);
    pump();
    choose(TOOL_ERASER);
    EXPECT_EQ(output().back(), "saved");
}

TEST_F(PluginEventsLifeTest, closingWithEventsOutstanding) {
    const xoj::sidebar_test::PoisonFreedMemory poison;
    install(R"LUA(xoj.events.on("toolChanged", function() report('told') end))LUA");
    control->getEvents().note(xoj::events::Event::TOOL);
    // TearDown closes without running the main loop first
}

}  // namespace

#endif
