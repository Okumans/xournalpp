/*
 * Xournal++
 *
 * xoj.document in the window: the selection, the page the user is on, what the user is doing, and who may change
 * things. All else is in the unit test DocumentApiTest
 *
 * @license GNU GPLv2 or later
 */

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../TextEditorTestPeer.h"
#include "control/Control.h"
#include "control/ToolHandler.h"
#include "control/tools/EditSelection.h"
#include "gui/XournalView.h"
#include "model/Document.h"
#include "model/Text.h"
#include "undo/UndoRedoHandler.h"

#include "InstalledPluginFixture.h"
#include "LuaApiFixture.h"
#include "WaitFor.h"

#ifdef ENABLE_PLUGINS

namespace {

using Lines = std::vector<std::string>;
using xoj::test::runMainLoop;
using xoj::test::waitFor;

class DocumentApiGtkTest: public LuaApiTest {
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

    static bool reports(const TestPlugin& p, size_t count) {
        return waitFor([&] { return p.output().size() >= count; }, 10);
    }

    void openTextAt(double x, double y, const char* words) {
        choose(TOOL_TEXT);
        view->startText(x, y);
        ASSERT_NE(view->getTextEditor(), nullptr);
        TextEditorTestPeer::commitString(view->getTextEditor(), words);
    }
    void addText(const char* words) {
        auto text = std::make_unique<Text>();
        text->setText(words);
        text->move(100, 100);
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(text)); });
        page->firePageChanged();
    }
    std::string firstText() const {
        return dynamic_cast<const Text&>(*page->getSelectedLayer()->getElementsView().front()).getText();
    }
};

TEST_F(DocumentApiGtkTest, aCommandEditsTheDocumentInOneStep) {
    addStroke(100);
    addStroke(200);
    EXPECT_EQ(run(R"(
        local d = xoj.document
        report(d.currentPage() == d.page(1), d.currentPage().background, d.currentPage().pdfPage)
        report(d.edit("Red", function()
            for _, e in ipairs(d.currentPage():elements()) do e.color = 0xff0000 end
        end))
    )"),
              (Lines{"true pdf 1", "true"}));
    EXPECT_NE(control->getUndoRedoHandler()->undoDescription().find("Red"), std::string::npos);
    for (const Element* e: page->getSelectedLayer()->getElementsView()) {
        EXPECT_EQ(static_cast<uint32_t>(e->getColor()) & 0xffffffU, 0xff0000U);
    }
    undo();
    EXPECT_FALSE(canUndo());
}

TEST_F(DocumentApiGtkTest, theSelectionIsReadSetAndKeptByAnEdit) {
    addStroke(100);
    addStroke(200);
    addStroke(300);
    EXPECT_EQ(run(R"(
        local d = xoj.document
        local a, b, c = table.unpack(d.currentPage():elements())
        report(#d.selection())
        report(d.select{ c, a })
        report(#d.selection(), d.selection()[1] == a, d.selection()[2] == c)
        report(d.edit("Wider", function() for _, e in ipairs(d.selection()) do e.lineWidth = 9 end end))
        report(#d.selection(), d.selection()[1] == a, a.lineWidth, b.lineWidth)
        d.edit("Away", function() a:remove() end)
        report(#d.selection())
        report(d.select{}, #d.selection())
    )"),
              (Lines{"0", "true", "2 true true", "true", "2 true 9.0 4.0", "1", "true 0"}));
    EXPECT_EQ(xournal->getSelection(), nullptr);
}

TEST_F(DocumentApiGtkTest, onlyWhatIsOnTheLayerInUseCanBeSelected) {
    addStroke(100);
    EXPECT_EQ(run(R"(
        local d = xoj.document
        local layer, e
        d.edit("Layer", function()
            layer = d.currentPage():insertLayer()
            e = layer:insert{ kind = "stroke", points = { { x = 1, y = 1 }, { x = 50, y = 50 } } }
        end)
        local ok, problem = pcall(d.select, { e })
        report(ok, problem:match("layer which is in use"))
    )"),
              (Lines{"false layer which is in use"}));
}

TEST_F(DocumentApiGtkTest, aCommandWritesTheOpenTextFirst) {
    openTextAt(300, 300, "colour");
    EXPECT_EQ(run(R"(
        report(xoj.document.edit("Replace text", function()
            for _, e in ipairs(xoj.document.elements()) do report(e:replaceText("colour", "color")) end
        end))
    )"),
              (Lines{"1", "true"}));
    EXPECT_EQ(view->getTextEditor(), nullptr);
    EXPECT_EQ(firstText(), "color");
}

TEST_F(DocumentApiGtkTest, aTimerLeavesTheOpenTextAlone) {
    addText("colour");
    addStroke(300);
    choose(TOOL_TEXT);
    view->startText(105, 105);
    ASSERT_NE(view->getTextEditor(), nullptr);
    ASSERT_NE(view->getTextEditor()->getHiddenElement(), nullptr) << "the text which is there was opened";
    auto& p = load(R"(
        xoj.timer(50, function(timer)
            timer:remove()
            local d = xoj.document
            local text, stroke = table.unpack(d.currentPage():elements())
            report(d.edit("Text", function() text:replaceText("colour", "color") end))
            report(d.edit("Stroke", function() stroke.lineWidth = 7 end))
        end)
    )");
    ASSERT_TRUE(reports(p, 2));
    EXPECT_EQ(p.output(), (Lines{"nil busy", "true"}));
    EXPECT_NE(view->getTextEditor(), nullptr) << "the user goes on writing";
    view->endText();
    EXPECT_EQ(firstText(), "colour");
}

TEST_F(DocumentApiGtkTest, aTimerDoesNotDisturbAGesture) {
    addStroke(150);
    choose(TOOL_ERASER);
    control->getToolHandler()->setEraserType(ERASER_TYPE_DEFAULT);
    view->onButtonPressEvent(pos(100, 150));
    ASSERT_TRUE(view->gestureHoldsElements());
    const auto pieces = elementCount();
    auto& p = load(R"(
        xoj.timer(50, function(timer)
            local result, why = xoj.document.edit("Red", function()
                for _, e in ipairs(xoj.document.elements()) do e.color = 0xff0000 end
            end)
            report(result, why)
            if result then timer:remove() end
        end)
    )");
    runMainLoop(300);
    for (const auto& line: p.output()) {
        EXPECT_EQ(line, "nil busy");
    }
    EXPECT_TRUE(view->gestureHoldsElements());
    EXPECT_EQ(elementCount(), pieces);
    view->onButtonReleaseEvent(pos(100, 150));
    ASSERT_TRUE(waitFor([&] { return !p.output().empty() && p.output().back() == "true nil"; }, 10));
    undo();
    undo();
    EXPECT_FALSE(canUndo());
    EXPECT_EQ(elementCount(), 1U) << "two steps: the erasure and the edit";
}

TEST_F(DocumentApiGtkTest, withoutPermissionOnlyTheUserCanAskForAChange) {
    addStroke(100);
    TestPlugin& p = load(R"(
        function change()
            local e = xoj.document.elements()[1]
            return pcall(xoj.document.edit, "Edit", function() e.lineWidth = e.lineWidth + 1 end)
        end
        function run() assert(change()) end
        xoj.timer(50, function(timer)
            timer:remove()
            local ok, problem = change()
            report(#xoj.document.elements(), ok, problem:find("edit", 1, true) ~= nil, (pcall(xoj.document.select, {})))
        end)
    )",
                         "permissions=files\n");
    ASSERT_TRUE(reports(p, 1));
    EXPECT_EQ(p.output(), Lines{"1 false true false"});
    const auto width = [&] {
        return dynamic_cast<const Stroke&>(*page->getSelectedLayer()->getElementsView().front()).getWidth();
    };
    EXPECT_EQ(width(), 4) << "a timer needs the permission \"edit\"";
    EXPECT_FALSE(canUndo());
    EXPECT_TRUE(p.call("run"));
    EXPECT_EQ(width(), 5) << "a command does not";
}

TEST_F(DocumentApiGtkTest, dataNeedThePermissionToBeWrittenNotToBeRead) {
    addStroke(100);
    TestPlugin& p = load(R"(
        function tag()
            return pcall(xoj.document.edit, "Tag", function()
                xoj.document.data = { tags = 1 }
                xoj.document.page(1).data = "page"
                xoj.document.elements()[1].data = { tag = "exam" }
            end)
        end
        function run() assert(tag()) end
        xoj.timer(50, function(timer)
            local e = xoj.document.elements{ hasData = true }[1]
            if e then
                timer:remove()
                report(e.data.tag, xoj.document.data.tags, xoj.document.page(1).data)
                return
            end
            local ok, problem = tag()
            report(ok, problem:find("edit", 1, true) ~= nil)
        end)
    )",
                         "permissions=files\n");
    ASSERT_TRUE(reports(p, 1));
    EXPECT_EQ(p.output().front(), "false true") << "a timer needs the permission \"edit\"";
    EXPECT_FALSE(canUndo());
    EXPECT_FALSE(changed());
    EXPECT_TRUE(p.call("run")) << "a command does not";
    EXPECT_TRUE(changed()) << "they are in the file, so it is to be saved";
    ASSERT_TRUE(waitFor([&] { return p.output().back() == "exam 1 page"; }, 10)) << p.output().back();
    undo();
    EXPECT_FALSE(canUndo()) << "one step";
    EXPECT_FALSE(changed());
}

TEST_F(DocumentApiGtkTest, dataOfAnElementAreAChangeOfItsPage) {
    addStroke(100);
    auto& p = load(R"(
        xoj.events.on("pagesEdited", function(c)
            for _, p in ipairs(c.pages) do report(p.page, p.revision == xoj.document.page(p.page).revision) end
        end)
        function run() xoj.document.edit("Tag", function() xoj.document.elements()[1].data = 1 end) end
    )");
    runMainLoop(100);
    EXPECT_TRUE(p.call("run"));
    ASSERT_TRUE(reports(p, 1));
    EXPECT_TRUE(p.call("run"));
    runMainLoop(200);
    EXPECT_EQ(p.output(), Lines{"1 true"}) << "the same data again are no change";
}

TEST_F(DocumentApiGtkTest, eventsCarryTheNameOfThePlugin) {
    addStroke(100);
    auto& p = load(R"(
        xoj.events.on("pagesEdited", function(c)
            for _, p in ipairs(c.pages) do
                report(p.page, p.revision == xoj.document.page(p.page).revision, "[" .. c.origin .. "]")
            end
        end)
        function run() xoj.document.edit("Red", function() xoj.document.elements()[1].color = 0xff0000 end) end
        function nothing()
            pcall(xoj.document.edit, "Red", function() xoj.document.elements()[1].color = 0xff00 error("no") end)
        end
    )");
    runMainLoop(100);
    EXPECT_TRUE(p.call("nothing"));
    runMainLoop(200);
    EXPECT_TRUE(p.output().empty()) << "nothing has happened";
    EXPECT_TRUE(p.call("run"));
    ASSERT_TRUE(reports(p, 1));
    ASSERT_EQ(p.output().size(), 1U);
    EXPECT_EQ(p.output()[0].find("1 true ["), 0U) << p.output()[0];
    EXPECT_EQ(p.output()[0].find("[]"), std::string::npos) << p.output()[0];
}

TEST_F(DocumentApiGtkTest, theFunctionsOfAppAreNotForTheInsideOfAnEdit) {
    addStroke(100);
    EXPECT_EQ(run(R"LUA(
        xoj.document.edit("Edit", function()
            for name, call in pairs{
                activateAction = function() app.activateAction("undo") end,
                addStrokes = function() app.addStrokes{ strokes = {} } end,
                changeCurrentPageBackground = function() app.changeCurrentPageBackground("graph") end,
                openFile = function() app.openFile("/nowhere.xopp") end,
                setCurrentPage = function() app.setCurrentPage(1) end,
            } do
                local ok, problem = pcall(call)
                if ok or not problem:find("cannot be called inside of xoj.document.edit", 1, true) then
                    report(name, ok, problem)
                end
            end
            report(app.getDocumentStructure().currentPage)
            xoj.document.elements()[1].color = 0xff0000
        end)
        app.activateAction("undo")
        report(xoj.document.elements()[1].color ~= 0xff0000)
    )LUA"),
              (Lines{"1", "true"}));
}

TEST_F(DocumentApiGtkTest, aPluginIsUnloadedWhileItsHandlesLive) {
    addStroke(100);
    load("local all = xoj.document.elements() all.page = xoj.document.page(1) function onUnload() report(#all) end "
         "xoj.timer(50, function() all[1].color = 1 end)");
    plugins.clear();
    runMainLoop(200);
    EXPECT_EQ(run("report(#xoj.document.elements())"), Lines{"1"});
}

TEST_F(DocumentApiGtkTest, handlesAreStaleAfterAnotherDocumentWasOpened) {
    addStroke(100);
    auto& p = load(R"(
        function keep() page = xoj.document.page(1) e = page:elements()[1] report(page:exists(), e:exists()) end
        function look() report(page:exists(), e:exists(), #xoj.document.pages(), pcall(function() return e.color end)) end
    )");
    EXPECT_TRUE(p.call("keep"));
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(pdfPath, false, -1, [](bool) {});
    pump();
    EXPECT_TRUE(p.call("look"));
    ASSERT_EQ(p.output().size(), 2U);
    EXPECT_EQ(p.output()[0], "true true");
    EXPECT_EQ(p.output()[1].find("false false 1 false "), 0U) << p.output()[1];
}

}  // namespace

#endif
