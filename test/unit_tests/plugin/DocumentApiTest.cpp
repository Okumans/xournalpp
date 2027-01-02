/*
 * Xournal++
 *
 * xoj.document for scripts, without a window: handles, values, and edits which are one undo step or nothing
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <string>
#include <utility>
#include <vector>

#include <cairo.h>
#include <config-features.h>
#include <gtest/gtest.h>

#ifdef ENABLE_PLUGINS

#include "control/edit/DocumentEditor.h"
#include "control/edit/WorkInProgress.h"
#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/DocumentListener.h"
#include "model/Extras.h"
#include "model/Image.h"
#include "model/Layer.h"
#include "model/LinkTarget.h"
#include "model/PageListener.h"
#include "model/RectangularElement.h"
#include "model/Shape.h"
#include "model/Stroke.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "plugin/DocumentValues.h"
#include "plugin/Plugin.h"
#include "plugin/PreviewItems.h"
#include "plugin/ScriptClock.h"
#include "plugin/ScriptDocument.h"
#include "plugin/ScriptDocuments.h"
#include "plugin/ScriptError.h"
#include "plugin/api/Tables.h"
#include "plugin/luapi_application.h"
#include "undo/UndoRedoHandler.h"
#include "util/OutputStream.h"

#include "DocumentEdit.h"
#include "KindValues.h"
#include "SpeedLimit.h"
#include "TempDir.h"
#include "filesystem.h"

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}

using namespace xoj::edit;
using xoj::plugin::DocumentWindow;
using xoj::plugin::ScriptDocument;
using xoj::plugin::ScriptDocuments;
using xoj::test::writeTo;

namespace {

using Lines = std::vector<std::string>;

struct Work: WorkInProgress {
    bool isGestureHoldingElements() const override { return gesture; }
    std::optional<OpenText> getOpenText() const override { return open; }
    std::function<void()> keepSelection(const std::vector<PageRef>&) override {
        return [] {};
    }
    bool gesture = false;
    std::optional<OpenText> open;
};

struct FakeWindow: DocumentWindow {
    void settle() override { ++settled; }
    PageId getCurrentPage() const override { return current; }
    std::vector<PageId> getSelectedPages() const override { return {current}; }
    std::vector<ElementId> getSelection() const override { return selection; }
    Selected select(PageId page, LayerId layer, const std::vector<ElementId>& elements) override {
        if (answer == Selected::DONE) {
            selection = elements;
            selectedOn = {page, layer};
        }
        return answer;
    }
    int settled = 0;
    PageId current = PageId::NONE;
    std::vector<ElementId> selection;
    std::pair<PageId, LayerId> selectedOn;
    Selected answer = Selected::DONE;
};

/// The Plugin behind a script, made without a window: the API functions ask it who calls them
struct TestedPlugin {
    explicit TestedPlugin(const std::string& name) {
        char* tmp = g_dir_make_tmp("xoj-document-api-XXXXXX", nullptr);
        folder = tmp;
        g_free(tmp);
        std::ofstream(folder / "plugin.ini") << "[default]\nenabled=true\n\n[plugin]\nmainfile=main.lua\n";
        plugin.emplace(nullptr, name, folder);
    }
    ~TestedPlugin() {
        std::error_code ignored;
        fs::remove_all(folder, ignored);
    }
    TestedPlugin(const TestedPlugin&) = delete;
    TestedPlugin& operator=(const TestedPlugin&) = delete;

    fs::path folder;
    std::optional<Plugin> plugin;
};

/// The state of one plugin. report(a, b, ...) adds a line to `lines`; step() calls onStep
class Script {
public:
    Script(Document& doc, DocumentEditor& editor, DocumentWindow* window, const std::string& name):
            plugin(name), clock(plugin.plugin->getClock()), L(luaL_newstate()), document(doc, editor, window, name) {
        clock.install(L);
        // As Plugin::loadScript() does
        lua_pushlightuserdata(L, &*plugin.plugin);
        lua_setfield(L, LUA_REGISTRYINDEX, "Xournalpp_Plugin");
        luaL_openlibs(L);
        luaL_requiref(L, "xoj", luaopen_xoj, 1);
        lua_pop(L, 1);
        ScriptDocuments::setFor(L, &documents);
        function("report", [](lua_State* state) {
            std::string line;
            for (int i = 1; i <= lua_gettop(state); ++i) {
                line += (i > 1 ? " " : "") + std::string(luaL_tolstring(state, i, nullptr));
                lua_pop(state, 1);
            }
            self(state).lines.push_back(line);
            return 0;
        });
        function("step", [](lua_State* state) {
            const char* what = self(state).onStep ? self(state).onStep() : nullptr;
            return what ? luaL_error(state, "%s", what) : 0;
        });
    }
    ~Script() { lua_close(L); }
    Script(const Script&) = delete;
    Script& operator=(const Script&) = delete;

    /// @return the error, or ""
    std::string run(const std::string& code) {
        clock.enter();
        const int status = luaL_loadbuffer(L, code.data(), code.size(), "=script") || lua_pcall(L, 0, 0, 0);
        clock.leave();
        std::string error;
        if (status) {
            const char* text = lua_tostring(L, -1);
            error = text ? text : "(no text)";
        }
        lua_settop(L, 0);
        return error;
    }
    /// What the code reports, and its error
    Lines report(const std::string& code) {
        lines.clear();
        if (const auto error = run(code); !error.empty()) {
            lines.push_back("error: " + error);
        }
        return std::exchange(lines, {});
    }

    TestedPlugin plugin;
    ScriptClock& clock;
    lua_State* L;
    ScriptDocument document;
    ScriptDocuments documents{document};
    Lines lines;
    std::function<const char*()> onStep;

private:
    static Script& self(lua_State* state) { return *static_cast<Script*>(lua_touserdata(state, lua_upvalueindex(1))); }
    void function(const char* name, lua_CFunction f) {
        lua_pushlightuserdata(L, this);
        lua_pushcclosure(L, f, 1);
        lua_setglobal(L, name);
    }
};

struct PageLog: PageListener {
    PageLog(const PageRef& page, int& events): events(events) { registerToHandler(page); }
    void elementChanged(const Element*) override { ++events; }
    void elementsChanged(const std::vector<const Element*>&, const Range&) override { ++events; }
    void rangeChanged(Range&) override { ++events; }
    void pageChanged() override { ++events; }
    void layerListChanged() override { ++events; }
    void layerInUseChanged() override { ++events; }
    void layersLookChanged() override { ++events; }
    int& events;
};

std::string saved(const Document& doc) {
    struct StringOutput: OutputStream {
        std::string data;
        void write(const char* d, size_t n) override { data.append(d, n); }
        void close() override {}
    } out;
    SaveHandler save;
    {
        std::shared_lock lock(doc);
        save.prepareSave(&doc, fs::path("document-api-test.xopp"));
    }
    save.saveTo(&out);
    return out.data;
}

PageRef newPage(std::initializer_list<const char*> lower, std::initializer_list<const char*> upper) {
    auto page = std::make_shared<XojPage>(500, 700, true);
    for (const auto& names: {lower, upper}) {
        page->addLayer(writeTo(*page), new Layer());
        Layer& layer = *page->getLayers().back();
        for (const char* name: names) {
            layer.addElement(writeTo(layer), xoj::test::makeElement(name));
        }
    }
    return page;
}

/// Two pages with two layers. There is one of nearly everything
class DocumentApiTest: public ::testing::Test {
protected:
    DocumentApiTest(): doc(&handler), undoRedo(doc, nullptr), editor(doc, undoRedo, work) {
        doc.addPage(writeTo(doc), newPage({"pen", "text", "marker"}, {"box", "labelled"}));
        doc.addPage(writeTo(doc), newPage({"marker", "line"}, {"arrow", "filled", "link"}));
        for (size_t i = 0; i < 2; ++i) {
            doc.getPage(i)->setSelectedLayerId(writeTo(doc), 1);
            logs.push_back(std::make_unique<PageLog>(doc.getPage(i), events));
        }
        window.current = doc.getPage(0)->getId();
        before = saved(doc);
        script = newScript();
    }

    std::unique_ptr<Script> newScript(std::string plugin = "test") {
        return std::make_unique<Script>(doc, editor, &window, std::move(plugin));
    }

    Lines report(const std::string& code) { return script->report(code); }
    std::string run(const std::string& code) { return script->run(code); }
    std::string expectError(const std::string& code, const std::string& words) {
        const std::string error = run(code);
        EXPECT_NE(error.find(words), std::string::npos) << code << "\n-> " << error;
        return error;
    }
    /// The code runs in an edit, which is to fail with these words
    void expectEditError(const std::string& code, const std::string& words) {
        const std::string error = expectError("xoj.document.edit('Edit', function() " + code + " end)", words);
        EXPECT_EQ(error.find("script:1: "), 0U) << "it says where: " << error;
    }

    void expectNothingHappened() {
        EXPECT_EQ(saved(doc), before);
        EXPECT_FALSE(undoRedo.canUndo());
        EXPECT_EQ(events, 0);
        EXPECT_EQ(script->document.getEdit(), nullptr);
        EXPECT_TRUE(doc.try_lock()) << "a lock is still held";
        doc.unlock();
    }
    void expectOneStep() {
        const std::string after = saved(doc);
        EXPECT_NE(after, before);
        ASSERT_TRUE(undoRedo.canUndo());
        for (int i = 0; i < 2; ++i) {
            undoRedo.undo();
            EXPECT_EQ(saved(doc), before);
            EXPECT_FALSE(undoRedo.canUndo());
            undoRedo.redo();
            EXPECT_EQ(saved(doc), after);
        }
    }

    const Element& at(size_t page, size_t layer, size_t element) {
        return *doc.getPage(page)->getLayers()[layer]->getElements()[element];
    }

    DocumentHandler handler;
    Document doc;
    UndoRedoHandler undoRedo;
    Work work;
    DocumentEditor editor;
    FakeWindow window;
    int events = 0;
    std::vector<std::unique_ptr<PageLog>> logs;
    std::string before;
    std::unique_ptr<Script> script;
};

// ---- Reading

TEST_F(DocumentApiTest, pagesAndLayersAreRead) {
    EXPECT_EQ(report(R"(
        local d = xoj.document
        report(#d.pages(), d.pageCount(), d.page(3), d.page(2).number)
        local page = d.page(1)
        report(page.width, page.height, page.background, page.backgroundColor == 0xffffff, page.pdfPage)
        report(#page:layers(), page:layer(2).number, page:layer(3), page.layerInUse == page:layer(1))
        local layer = d.page(2):layer(1)
        report(layer.page == d.page(2), layer.page == page, layer.name, layer.visible)
        report(math.type(page.id), math.type(page.revision), page.nonsense, layer[1])
        report(d.currentPage() == page)
    )"),
              (Lines{"2 2 nil 2", "500.0 700.0 lined true nil", "2 2 nil true", "true false  true",
                     "integer integer nil nil", "true"}));
    expectNothingHappened();
}

TEST_F(DocumentApiTest, elementsAreFoundByKindAndLayer) {
    EXPECT_EQ(report(R"(
        local d = xoj.document
        local function kinds(list)
            local names = {}
            for i, e in ipairs(list) do names[i] = e.kind end
            return table.concat(names, ",")
        end
        report(kinds(d.elements()))
        report(kinds(d.elements{ kind = "stroke" }))
        report(kinds(d.page(1):elements()))
        report(kinds(d.page(1):elements{ layer = 2 }), kinds(d.page(1):elements{ layer = d.page(1):layer(1), kind = "text" }))
        report(kinds(d.page(2):layer(2):elements()), kinds(d.page(2):layer(2):elements{ kind = "link" }))
        local e = d.page(2):elements()[4]
        report(e.kind, e.page.number, e.layer.number, e:position(), e.tool, e.fillOpacity > 0.7)
    )"),
              (Lines{"stroke,text,stroke,shape,shape,stroke,text,shape,stroke,link", "stroke,stroke,stroke,stroke",
                     "stroke,text,stroke,shape,shape", "shape,shape text", "shape,stroke,link link",
                     "stroke 2 2 2 pen true"}));
    expectError("xoj.document.elements{ kind = 'strokes' }", "script:1: there is no kind of element \"strokes\"");
    expectError("xoj.document.elements{ layer = 1 }", "there is no option \"layer\"");
    expectError("xoj.document.elements('stroke')", "must be a table");
    expectError("xoj.document.page(1):elements{ layer = 3 }", "no such layer");
    expectError("xoj.document.page(1):elements{ layer = xoj.document.page(2):layer(1) }", "no such layer");
    expectError("xoj.document.page(1):layer(0)", "count from 1");
    expectError("xoj.document.page('first')", "number expected");
    expectNothingHappened();
}

TEST_F(DocumentApiTest, valuesAreThoseOfLua) {
    EXPECT_EQ(report(R"(
        local d = xoj.document
        local pen, text = table.unpack(d.page(1):elements())
        report(pen.color == 0x101010, pen.lineWidth, pen.fill, pen.fillOpacity, pen.lineStyle)
        report(#pen.points, pen.points[1].x, pen.points[1].width, d.page(1):elements()[3].points[1].width)
        report(text.textColor == d.MIXED, text.textColor, text.font.size, text.font.name, text.textHighlightOpacity > 0.4)
        local box, labelled = table.unpack(d.page(1):elements{ layer = 2 })
        report(box.x, box.y, box.width, box.height, box.fill == 0x112233, box.shape, box.text)
        report(labelled.textColor == d.MIXED, labelled.fontSize, labelled.fill)
        local p = pen:properties()
        report(p.color == pen.color, p.tool, p.font, p.x)
    )"),
              (Lines{"true 1.41 nil false plain", "3 20.0 0.7 nil", "true mixed 12.0 Sans true",
                     "60.0 80.0 80.0 40.0 true rectangle nil", "true 12.0 false", "true pen nil nil"}));
}

TEST_F(DocumentApiTest, everyPropertyOfEveryKindCanBeReadAndWrittenBack) {
    // What a script gets, it can set, and then nothing has changed
    std::vector<ElementId> ids;
    Layer& layer = *doc.getPage(0)->getLayers()[0];
    {
        const DocumentWrite write(doc);
        for (const auto& id: xoj::test::ELEMENTS) {
            layer.addElement(write, xoj::test::makeElement(id));
        }
    }
    EXPECT_EQ(report(R"(
        local count = 0
        local result = xoj.document.edit("Same", function()
            for _, e in ipairs(xoj.document.elements()) do
                for name, value in pairs(e:properties()) do
                    count = count + 1
                    if value ~= xoj.document.MIXED then
                        local ok, problem = pcall(function() e[name] = value end)
                        if not ok and not problem:find("only be read") and not problem:find("cannot be changed")
                                and not (value == false and name:find("Opacity")) then
                            report(e.kind, name, problem)
                        end
                    end
                end
            end
        end)
        report(result, count > 100)
    )"),
              (Lines{"false true"}));
}

/// A field or function of a handle would hide a property of the same name
TEST_F(DocumentApiTest, noPropertyHasTheNameOfAField) {
    xoj::test::forEachProperty([&](const Element&, const xoj::kinds::Property& p) {
        const std::string name(p.name);
        for (const char* reserved:
             {"id", "kind", "page", "layer", "x", "y", "width", "height", "data", "link", "image"}) {
            EXPECT_NE(name, reserved);
        }
        luaL_getmetatable(script->L, "xoj.Element");
        lua_getfield(script->L, -1, "__methods");
        ASSERT_TRUE(lua_istable(script->L, -1));
        lua_getfield(script->L, -1, name.c_str());
        EXPECT_TRUE(lua_isnil(script->L, -1)) << name;
        lua_settop(script->L, 0);
    });
}

TEST_F(DocumentApiTest, withoutAWindowSomeFunctionsSayWhy) {
    window.current = PageId::NONE;
    for (const char* code: {"xoj.document.currentPage()", "xoj.document.selectedPages()", "xoj.document.selection()",
                            "xoj.document.select{}"}) {
        expectError(code, "needs the application window");
    }
    ScriptDocuments::setFor(script->L, nullptr);
    expectError("xoj.document.pages()", "there is no document");
    ScriptDocuments::setFor(script->L, &script->documents);
}

// ---- Handles

TEST_F(DocumentApiTest, handlesOfTheSameThingAreEqual) {
    EXPECT_EQ(report(R"(
        local d = xoj.document
        local a, b = d.page(1):elements(), d.page(1):elements()
        report(a[1] == b[1], a[1] == a[2], a[1] == d.page(1), a[1].id == b[1].id, d.MIXED == d.MIXED, a[1] == 1)
        report(tostring(a[1]) == "element " .. a[1].id, tostring(d.page(1)) == "page " .. d.page(1).id)
    )"),
              (Lines{"true false false true true false", "true true"}));
}

TEST_F(DocumentApiTest, aStaleHandleSaysSoAndIsGoodAgainAfterUndo) {
    ASSERT_EQ(run(R"(
        d = xoj.document
        page, layer, e = d.page(2), d.page(2):layer(1), d.page(2):layer(1):elements()[1]
        onOtherLayer = d.page(2):layer(2):elements()[1]
        function state() report(page:exists(), layer:exists(), e:exists(), onOtherLayer:exists()) end
        id = e.id
        d.edit("One", function() e:remove() end)
        state()
        d.edit("Two", function() layer:remove() end)
        state()
        d.edit("Three", function() page:remove() end)
        state()
    )"),
              "");
    EXPECT_EQ(std::exchange(script->lines, {}),
              (Lines{"true true false true", "true false false true", "false false false false"}));

    for (const char* code: {"return e.color", "return e.kind", "return e.x", "e:position()", "e:properties()",
                            "return e.layer", "return e.page", "return e.nonsense"}) {
        expectError(code, "this element is not in the document (any more)");
        expectEditError(code, "this element is not in the document (any more)");
    }
    for (const char* code: {"e.color = 1", "e.x = 1", "e:remove()", "e:move(1, 1)", "e:replaceText('a', 'b')",
                            "e:moveTo(d.page(1):layer(1))"}) {
        expectEditError(code, "this element is not in the document (any more)");
    }
    for (const char* code:
         {"return layer.number", "layer:elements()", "layer:move(1)", "layer:insert{ kind = 'text', text = 'a' }",
          "d.page(1):elements()[1]:moveTo(layer)", "layer:remove()"}) {
        expectEditError(code, "this layer is not in the document (any more)");
    }
    for (const char* code: {"return page.width", "page:elements()", "page:layers()", "page.width = 5", "page:move(1)",
                            "page:insertLayer()", "page:remove()"}) {
        expectEditError(code, "this page is not in the document (any more)");
    }

    undoRedo.undo();
    EXPECT_EQ(report("state()"), Lines{"true false false true"});
    undoRedo.undo();
    EXPECT_EQ(report("state()"), Lines{"true true false true"});
    undoRedo.undo();
    EXPECT_EQ(report("state() report(e.id == id, e.kind, e.tool)"),
              (Lines{"true true true true", "true stroke highlighter"}));
    undoRedo.redo();
    EXPECT_EQ(report("state()"), Lines{"true true false true"});
}

TEST_F(DocumentApiTest, handlesOfAnotherDocumentAreStale) {
    ASSERT_EQ(run("page = xoj.document.page(1) layer = page:layer(1) e = layer:elements()[1]"), "");
    DocumentHandler otherHandler;
    Document other(&otherHandler);
    other.addPage(writeTo(other), newPage({"text"}, {}));
    doc = other;
    EXPECT_EQ(report("report(page:exists(), layer:exists(), e:exists(), #xoj.document.elements())"),
              Lines{"false false false 1"});
    {
        const DocumentWrite write(doc);
        doc.clear(write);
    }
    EXPECT_EQ(report("report(page:exists(), #xoj.document.pages(), #xoj.document.elements())"), Lines{"false 0 0"});
}

TEST_F(DocumentApiTest, handlesFollowAChangedOrMovedElement) {
    EXPECT_EQ(report(R"(
        local d = xoj.document
        local e = d.page(1):elements()[1]
        d.edit("Change", function()
            e.lineWidth = 7
            e:moveTo(d.page(2):layer(2), 2)
            report(e.lineWidth, e.page.number, e.layer.number, e:position())
        end)
        report(e.lineWidth, e.page.number, e.layer.number, e:position(), e == d.page(2):layer(2):elements()[2])
    )"),
              (Lines{"7.0 2 2 2", "7.0 2 2 2 true"}));
    undoRedo.undo();
    EXPECT_EQ(report("local e = xoj.document.page(1):elements()[1] report(e.lineWidth, e:position())"),
              Lines{"1.41 1"});
}

// ---- Edits

TEST_F(DocumentApiTest, anEditIsOneStepWithItsText) {
    EXPECT_EQ(report(R"(
        local d = xoj.document
        local result, reason = d.edit("Much at once", function()
            for _, e in ipairs(d.elements{ kind = "stroke" }) do e.color = 0xff0000 end
            d.page(1):elements()[2]:remove()
        end)
        report(result, reason)
    )"),
              Lines{"true nil"});
    EXPECT_GT(events, 0);
    EXPECT_NE(undoRedo.undoDescription().find("Much at once"), std::string::npos);
    EXPECT_EQ(at(0, 0, 0).getColor(), Color(0xffff0000U));
    EXPECT_EQ(at(0, 0, 1).getColor(), Color(0x7fff0000U)) << "a highlighter stays as opaque as it was";
    expectOneStep();
    EXPECT_EQ(window.settled, 1);
}

TEST_F(DocumentApiTest, anEditWhichChangesNothingIsNoStep) {
    EXPECT_EQ(report(R"(
        local d = xoj.document
        local e = d.page(1):elements()[1]
        report(d.edit("Nothing", function() end))
        report(d.edit("The same", function() e.color = e.color e:move(0, 0) end))
        report(d.edit("Not wanted", function() e.color = 0xff0000 d.page(2):remove() return false end))
        report(d.edit("Other results count as yes", function() return nil end))
    )"),
              (Lines{"false", "false", "false", "false"}));
    expectNothingHappened();
}

/// Uses all that changes something
const std::string EVERYTHING = R"(
    local d = xoj.document
    local first, second = table.unpack(d.pages())
    local pen, text = table.unpack(first:elements())
    step() pen.color = 0xff0000
    step() pen.points = { { x = 1, y = 1 }, { x = 9, y = 9 } }
    step() text:replaceText("words", "letters")
    step() first:elements()[3]:moveTo(second:layer(2), 1)
    step() local page = d.insertPage(1, { width = 100, background = "graph" })
    step() local layer = page:insertLayer(1, { name = "Notes" })
    step() local made = layer:insert{ kind = "text", text = "Hello", x = 5, y = 5 }
    step() made.bold = true
    step() pen:moveTo(layer)
    step() pen.x = 40
    step() layer:move(2)
    step() first:layer(2):remove()
    step() page.backgroundColor = 0xeeeeee
    step() page:move(2)
    step() second:layer(1):elements()[1]:remove()
    step() d.page(3).height = 99
    step() first:remove()
    step()
)";

TEST_F(DocumentApiTest, everythingAtOnceIsOneStep) {
    ASSERT_EQ(run("xoj.document.edit('All', function() " + EVERYTHING + " end)"), "");
    EXPECT_EQ(doc.getPageCount(), 2U);
    expectOneStep();
    EXPECT_EQ(report(R"(
        local page = xoj.document.page(1)
        report(page.width, page.height, page.background, page:layer(2).name, #page:layer(2):elements())
        local text, pen = table.unpack(page:layer(2):elements())
        report(text.text, text.bold, pen.x, pen.color == 0xff0000)
    )"),
              (Lines{"100.0 700.0 graph Notes 2", "Hello true 40.0 true"}));
}

TEST_F(DocumentApiTest, anErrorAtAnyPointLeavesEverythingAsItWas) {
    int steps = 0;
    for (int failing = 1;; ++failing) {
        SCOPED_TRACE(failing);
        steps = 0;
        script->onStep = [&]() -> const char* { return ++steps == failing ? "stop here" : nullptr; };
        const auto lines =
                report("report(pcall(xoj.document.edit, 'All', function() " + EVERYTHING + " return false end))");
        ASSERT_EQ(lines.size(), 1U);
        expectNothingHappened();
        if (steps < failing) {
            EXPECT_EQ(lines[0], "true false");
            break;
        }
        EXPECT_NE(lines[0].find("stop here"), std::string::npos) << lines[0];
        EXPECT_EQ(lines[0].find("false "), 0U);
    }
    EXPECT_EQ(steps, 18);
}

TEST_F(DocumentApiTest, aTimeOutAtAnyPointLeavesEverythingAsItWas) {
    ASSERT_EQ(run("function hang() while true do end end"), "");
    std::string code = EVERYTHING;
    for (size_t pos = 0; (pos = code.find("step()", pos)) != std::string::npos; pos += 7) {
        code.replace(pos, 6, "count()");
    }
    script->clock.setLimit(std::chrono::milliseconds(20));
    for (int failing = 1; failing <= 18; ++failing) {
        SCOPED_TRACE(failing);
        // It catches errors, which does not help
        const std::string error =
                run("local n = 0 local function count() n = n + 1 if n == " + std::to_string(failing) +
                    " then pcall(hang) end end xoj.document.edit('All', function() " + code + " end)");
        EXPECT_NE(error.find("time limit"), std::string::npos) << error;
        expectNothingHappened();
    }
    // And the next one works
    script->clock.setLimit(std::chrono::seconds(10));
    EXPECT_EQ(report("report(xoj.document.edit('Fine', function() xoj.document.page(1).width = 9 end))"),
              Lines{"true"});
}

TEST_F(DocumentApiTest, theErrorOfTheFunctionReachesTheCallerUnchanged) {
    EXPECT_EQ(report(R"(
        local ok, e = pcall(xoj.document.edit, "Edit", function() error({ code = 7 }) end)
        report(ok, e.code)
        report(pcall(xoj.document.edit, "Edit", function() error("no", 0) end))
        -- Without a value: nil up to Lua 5.4, a text of Lua from 5.5 on
        local _, plain = pcall(function() error() end)
        local done, none = pcall(xoj.document.edit, "Edit", function() error() end)
        report(done, none == plain)
    )"),
              (Lines{"false 7", "false no", "false true"}));
    expectNothingHappened();
}

TEST_F(DocumentApiTest, wrongArgumentsOfAnEdit) {
    expectError("xoj.document.edit(function() end)", "string expected");
    expectError("xoj.document.edit('Text')", "function expected");
    expectError("xoj.document.edit('', function() end)", "needs a text");
    expectError("xoj.document.edit('\\xff', function() end)", "UTF-8");
    expectNothingHappened();
}

TEST_F(DocumentApiTest, aChangeNeedsAnEdit) {
    for (const char* code: {"e.color = 1", "e.x = 1", "e:move(1, 1)", "e:moveTo(layer)", "e:remove()",
                            "e:replaceText('a', 'b')", "layer:insert{ kind = 'text', text = 'a' }", "layer:move(1)",
                            "layer:remove()", "page:insertLayer()", "page:move(1)", "page:remove()", "page.width = 5",
                            "page.background = 'graph'", "xoj.document.insertPage()"}) {
        expectError(std::string("local page = xoj.document.page(1) local layer = page:layer(1) local e = "
                                "layer:elements()[1] ") +
                            code,
                    "changes are made inside of xoj.document.edit");
    }
    expectNothingHappened();
}

TEST_F(DocumentApiTest, notEverythingCanBeDoneInAnEdit) {
    expectEditError("xoj.document.edit('Inner', function() end)", "cannot be called inside of xoj.document.edit()");
    expectEditError("xoj.document.select{}", "cannot be called inside of xoj.document.edit()");
    expectEditError("xoj.commands.run('app.undo')", "cannot be called inside of xoj.document.edit()");
    expectNothingHappened();
    // The outer one does not suffer if the script catches it
    EXPECT_EQ(report(R"(report(xoj.document.edit('Outer', function()
                  pcall(xoj.document.edit, 'Inner', function() end)
                  xoj.document.page(1).width = 9
              end)))"),
              Lines{"true"});
}

TEST_F(DocumentApiTest, wrongValuesAreErrorsWhichSayWhatIsWrong) {
    const std::string pen = "local e = xoj.document.page(1):elements()[1] ";
    expectEditError(pen + "e.lineWidth = -1", "\"lineWidth\" of this stroke cannot be -1");
    expectEditError(pen + "e.lineWidth = '3'", "\"lineWidth\": must be a finite number");
    expectEditError(pen + "e.lineWidth = 0/0", "finite number");
    expectEditError(pen + "e.lineWidth = nil", "nil is no value");
    expectEditError(pen + "e.lineWidth = false", "\"lineWidth\" of this stroke cannot be false");
    expectEditError(pen + "e.lineWidth = xoj.document.MIXED", "no values to set");
    expectEditError(pen + "e.color = 0x80ff0000", "must be a color such as 0xff0000");
    expectEditError(pen + "e.color = 'red'", "must be a color");
    expectEditError(pen + "e.lineStyle = 'wavy'", "is no line style");
    expectEditError(pen + "e.points = { { x = 1, y = 1 } }", "\"points\" of this stroke cannot be set to this table");
    expectEditError(pen + "e.points = { { x = 1, y = 1 }, 5 }", "point 2 must be a table");
    expectEditError(pen + "e.points = { { x = 1, y = 1, width = -1 }, { x = 1, y = 2 } }", "not be negative");
    expectEditError(pen + "e.tool = 'highlighter'", "\"tool\" of this stroke can only be read");
    expectEditError(pen + "e.font = { name = 'Sans', size = 3 }", "this stroke has no \"font\"");
    expectEditError(pen + "e.colour = 1", "this stroke has no \"colour\"");
    expectEditError(pen + "e.id = 1", "\"id\" of this element can only be read");
    expectEditError(pen + "e.width = 1", "can only be read");
    expectEditError(pen + "e.remove = 1", "can only be read");
    expectEditError(pen + "e.x = 'left'", "\"x\": must be a finite number");
    expectEditError(pen + "e:move(1)", "\"dy\": must be a finite number");
    expectEditError(pen + "e:replaceText('', 'a')", "must not be empty");
    const std::string text = "local e = xoj.document.page(1):elements()[2] ";
    expectEditError(text + "e.font = { name = 'Sans' }", "needs a name and a size");
    expectEditError(text + "e.font = 'Sans 12'", "must be a font");
    expectEditError(text + "e.bold = 1", "must be true or false");
    expectEditError(text + "e.text = '\\xff'", "UTF-8");
    expectEditError(text + "e.textAlignment = 'middle'", "cannot be middle");
    const std::string page = "local page = xoj.document.page(1) ";
    expectEditError(page + "page.width = 0", "\"width\": must be a number above 0");
    expectEditError(page + "page.background = 'pdf'", "no paper which a script can choose");
    expectEditError(page + "page.background = ':pdf'", "no paper which a script can choose");
    expectEditError(page + "page.number = 2", "can only be read");
    expectEditError(page + "page.color = 2", "a page has no \"color\"");
    expectEditError(page + "page:insertLayer(0)", "count from 1");
    expectEditError(page + "page:insertLayer(1, { title = 'x' })", "there is no option \"title\"");
    expectEditError(page + "page:layer(1):insert{ text = 'x' }", "needs a \"kind\"");
    expectEditError(page + "page:layer(1):insert{ kind = 'text' }", "text");
    expectEditError(page + "page:layer(1):insert{ kind = 'text', text = 'x', lineWidth = 1 }", "has no \"lineWidth\"");
    expectEditError(page + "page:layer(1):insert{ kind = 'image' }", "needs \"image\"");
    expectEditError(page + "xoj.document.insertPage(1, { width = -1 })", "\"width\": must be a number above 0");
    expectEditError(page + "page:remove() xoj.document.page(1):remove()", "last page cannot be deleted");
    expectNothingHappened();
}

TEST_F(DocumentApiTest, aFieldOfAHandleIsNoWayAroundTheMethods) {
    // The functions of one type do not take a handle of another, or anything else
    expectError("local p = xoj.document.page(1) p.exists(p:layer(1))", "xoj.Page expected");
    expectError("local p = xoj.document.page(1) p.exists({})", "xoj.Page expected");
    expectError("local p = xoj.document.page(1) p.exists()", "xoj.Page expected");
}

TEST_F(DocumentApiTest, newPagesTakeAfterTheOneBefore) {
    EXPECT_EQ(report(R"(
        local d = xoj.document
        d.edit("Pages", function()
            d.page(2).width = 321
            d.page(2).background = "ruled"
            local last = d.insertPage()
            local first = d.insertPage(1, { height = 50, backgroundColor = 0xaabbcc })
            report(last.number, last.width, last.background, #last:layers())
            report(first.number, first.width, first.height, first.background, first.backgroundColor == 0xaabbcc)
        end)
        report(d.pageCount(), d.page(4).width)
    )"),
              (Lines{"4 321.0 ruled 1", "1 500.0 50.0 lined true", "4 321.0"}));
    expectOneStep();
}

TEST_F(DocumentApiTest, aNewLayerIsNotTheOneInUse) {
    EXPECT_EQ(report(R"(
        local page = xoj.document.page(1)
        local used = page.layerInUse
        xoj.document.edit("Layer", function() page:insertLayer(1) report(page.layerInUse == used) end)
        report(page.layerInUse == used, used.number)
    )"),
              (Lines{"true", "true 2"}));
    expectOneStep();
}

TEST_F(DocumentApiTest, theOrderCanBeChanged) {
    EXPECT_EQ(report(R"(
        local d = xoj.document
        local a, b, c = table.unpack(d.page(1):layer(1):elements())
        local one, two = table.unpack(d.pages())
        d.edit("Order", function()
            a:moveTo(a.layer)
            c:moveTo(c.layer, 1)
            one:move(2)
            two:layer(1):move(2)
        end)
        report(c:position(), b:position(), a:position(), one.number, two.number, two:layer(2):elements()[1].tool)
        d.edit("Order", function() one:move(1) end)
        report(one.number)
    )"),
              (Lines{"1 2 3 2 1 highlighter", "1"}));
}

TEST_F(DocumentApiTest, nowIsNotTheTime) {
    const std::string change = "report(xoj.document.edit('Edit', function() xoj.document.page(1):elements()[2].bold = "
                               "true end))";
    work.gesture = true;
    EXPECT_EQ(report(change), Lines{"nil busy"}) << "the user draws";
    expectNothingHappened();
    work.gesture = false;

    work.open = WorkInProgress::OpenText{doc.getPage(0)->getId(), doc.getPage(0)->getLayers()[0]->getId(),
                                         at(0, 0, 1).getElementId()};
    EXPECT_EQ(report(change), Lines{"nil busy"}) << "the user writes in it";
    EXPECT_EQ(report("report(xoj.document.edit('Edit', function() xoj.document.page(1):remove() end))"),
              Lines{"nil busy"});
    EXPECT_EQ(report(R"(report(xoj.document.edit('Edit', function()
                  report(pcall(function() xoj.document.page(1):elements()[2].bold = true end))
              end)))"),
              (Lines{"false busy: the user has this text open in the text editor", "false"}));
    expectNothingHappened();
    EXPECT_EQ(report("report(xoj.document.edit('Edit', function() xoj.document.page(1):elements()[1].color = 5 end))"),
              Lines{"true"})
            << "the others are free";
}

TEST_F(DocumentApiTest, theDocumentGoesAwayDuringAnEdit) {
    for (const bool catches: {false, true}) {
        script->onStep = [&]() -> const char* {
            const DocumentWrite write(doc);
            doc.getPage(1)->setSize(write, 10, 10);
            return nullptr;
        };
        EXPECT_EQ(report("report(xoj.document.edit('Edit', function() local e = xoj.document.page(1):elements()[1] "
                         "e.color = 1 step() " +
                         std::string(catches ? "pcall(function() e.color = 2 end)" : "e.color = 2") + " end))"),
                  Lines{"nil changed"});
        EXPECT_FALSE(undoRedo.canUndo());
        EXPECT_EQ(at(0, 0, 0).getColor(), Color(0xff101010U));
    }
}

TEST_F(DocumentApiTest, twoPluginsDoNotDisturbEachOther) {
    auto other = newScript();
    ASSERT_EQ(run("e = xoj.document.page(1):elements()[1]"), "");
    ASSERT_EQ(other->run("e = xoj.document.page(1):elements()[1]"), "");
    Lines inner;
    script->onStep = [&]() -> const char* {
        // An event which runs the other one in the middle: it sees the document, and may not change it now
        inner = other->report("report(e.lineWidth, xoj.document.edit('Other', function() e.color = 1 end))");
        return nullptr;
    };
    EXPECT_EQ(report("report(xoj.document.edit('Edit', function() e.lineWidth = 5 step() end))"), Lines{"true"});
    EXPECT_EQ(inner, Lines{"1.41 nil busy"});
    EXPECT_EQ(other->report("report(e.lineWidth, xoj.document.edit('Other', function() e.color = 1 end))"),
              Lines{"5.0 true"});
    EXPECT_EQ(report("report(e.color)"), Lines{"1"});

    // One of them goes while its handles live
    other.reset();
    EXPECT_EQ(report("report(e.color)"), Lines{"1"});
    undoRedo.undo();
    undoRedo.undo();
    EXPECT_EQ(saved(doc), before);
}

TEST_F(DocumentApiTest, replacedTextKeepsStylesAndLinks) {
    {
        const DocumentWrite write(doc);
        auto text = xoj::test::kindText("a colour and a colour", Color(0xff000000U));
        text->setBold(2, 8, true);
        text->setLinkRange(15, 21, std::make_shared<UrlTarget>("https://example.org"));
        doc.getPage(1)->getLayers()[0]->addElement(write, std::move(text));
    }
    before = saved(doc);
    EXPECT_EQ(report(R"(
        local count = 0
        xoj.document.edit("Replace text", function()
            for _, e in ipairs(xoj.document.elements()) do
                count = count + e:replaceText("colour", "color") + e:replaceText("two words", "one")
            end
        end)
        report(count)
    )"),
              Lines{"3"});
    const auto& text = static_cast<const Text&>(at(1, 0, 2));
    EXPECT_EQ(text.getText(), "a color and a color");
    EXPECT_NE(text.getLinkAtByteOffset(15), nullptr);
    EXPECT_EQ(text.getLinkAtByteOffset(10), nullptr);
    ASSERT_EQ(text.getStyleRuns().size(), 2U);
    EXPECT_EQ(text.getStyleRuns()[0].start, 2U);
    EXPECT_EQ(text.getStyleRuns()[0].end, 7U);
    EXPECT_EQ(static_cast<const Shape&>(at(0, 1, 1)).getLabel()->getText(), "one");
    expectOneStep();
}

TEST_F(DocumentApiTest, aTextWithoutWordsIsRemoved) {
    EXPECT_EQ(report(R"(
        local d = xoj.document
        local text = d.page(2):elements{ kind = "text" }[1]
        d.edit("Replace text", function() report(text:replaceText("words of one look", ""), text:exists()) end)
        report(text:exists())
    )"),
              (Lines{"1 false", "false"}));
    expectOneStep();
}

TEST_F(DocumentApiTest, everyHighlighterOfTheNotebookGetsThinner) {
    EXPECT_EQ(report(R"(
        report(xoj.document.edit("Thinner highlighters", function()
            for _, e in ipairs(xoj.document.elements{ kind = "stroke" }) do
                if e.tool == "highlighter" then e.lineWidth = e.lineWidth / 2 end
            end
        end))
        for _, e in ipairs(xoj.document.elements{ kind = "stroke" }) do report(e.tool, e.lineWidth) end
    )"),
              (Lines{"true", "pen 1.41", "highlighter 4.25", "highlighter 4.25", "pen 2.26"}));
    expectOneStep();
}

TEST_F(DocumentApiTest, theSelectionIsReadAndSet) {
    window.selection = {at(0, 0, 0).getElementId()};
    EXPECT_EQ(report(R"(
        local d = xoj.document
        report(#d.selection(), d.selection()[1] == d.page(1):elements()[1])
        report(d.select(d.page(2):layer(1):elements()))
        report(#d.selection())
    )"),
              (Lines{"1 true", "true", "2"}));
    EXPECT_EQ(window.selectedOn, std::pair(doc.getPage(1)->getId(), doc.getPage(1)->getLayers()[0]->getId()));
    expectError("xoj.document.select(xoj.document.elements())", "must be on the same layer");
    expectError("xoj.document.select{ xoj.document.page(1) }", "only elements can be selected");
    window.answer = DocumentWindow::Selected::BUSY;
    EXPECT_EQ(report("report(xoj.document.select{})"), Lines{"nil busy"});
    window.answer = DocumentWindow::Selected::NOT_IN_USE;
    expectError("xoj.document.select(xoj.document.page(1):layer(2):elements())", "the layer which is in use");
}

// ---- A kind which this library has never heard of

constexpr auto STAMP_TYPE = static_cast<ElementType>(9);

class Stamp final: public RectangularElement {
public:
    Stamp(): RectangularElement(STAMP_TYPE) {}
    ElementPtr clone() const override {
        auto s = std::make_unique<Stamp>();
        s->setColor(getColor());
        s->setTransformation(getTransformation());
        s->ink = ink;
        return s;
    }
    void calcSize() const override { snappedBounds = boundingBox = {getOrigin().x, getOrigin().y, 20, 10}; }
    void serialize(ObjectOutputStream& out) const override {
        RectangularElement::serialize(out);
        out.writeDouble(ink);
    }
    double ink = 0.5;
};

constexpr xoj::kinds::Property STAMP_PROPERTIES[] = {
        {.name = "ink",
         .type = xoj::kinds::ValueType::NUMBER,
         .get = [](const Element& e) -> xoj::kinds::PropertyValue { return static_cast<const Stamp&>(e).ink; },
         .set =
                 [](Element& e, const xoj::kinds::PropertyValue& v) {
                     const auto* d = std::get_if<double>(&v);
                     return d && *d <= 1 && (static_cast<Stamp&>(e).ink = *d, true);
                 },
         .undoText = "Change ink"},
};

class StampKind final: public xoj::kinds::ElementKind {
public:
    std::string_view id() const override { return "stamp"; }
    std::string undoText(xoj::kinds::UndoVerb) const override { return "Stamp"; }
    std::span<const xoj::kinds::Property> properties() const override { return STAMP_PROPERTIES; }
    std::string searchText(const Element&) const override { return "approved"; }
    ElementPtr make(xoj::kinds::Values&, std::string&) const override { return std::make_unique<Stamp>(); }
};

const StampKind STAMP_KIND;

TEST_F(DocumentApiTest, aKindWhichIsRegisteredLaterWorksByItself) {
    expectError("xoj.document.elements{ kind = 'stamp' }", "there is no kind");
    const auto registration = xoj::kinds::registerKind(STAMP_TYPE, STAMP_KIND);
    EXPECT_EQ(report(R"(
        local d = xoj.document
        local e
        d.edit("Stamp", function() e = d.page(1):layer(1):insert{ kind = "stamp", ink = 0.25, x = 30 } end)
        report(#d.elements{ kind = "stamp" }, e.kind, e.ink, e.x, e.color)
        d.edit("Ink", function() e.ink = 0.75 report(e:replaceText("approved", "refused")) end)
        report(e.ink, e:properties().ink)
        report(pcall(d.edit, "Ink", function() e.ink = 2 end))
        d.edit("Away", function() e:remove() end)
    )"),
              (Lines{"1 stamp 0.25 30.0 nil", "0", "0.75 0.75", "false script:8: \"ink\" of this stamp cannot be 2"}));
    undoRedo.clearContents();  // It has stamps, which are to go before their kind
}

// ---- Large documents

TEST_F(DocumentApiTest, aHundredThousandElementsAreNoTrouble) {
    constexpr int COUNT = 100'000;
    {
        const DocumentWrite write(doc);
        for (int i = 0; i < COUNT; ++i) {
            // On ten pages, as ten of them would be the usual large notebook
            if (i % (COUNT / 10) == 0) {
                doc.addPage(write, std::make_shared<XojPage>(500, 700));
            }
            const auto page = doc.getPage(doc.getPageCount() - 1);
            page->getLayers()[0]->addElement(write, xoj::test::makeElement(i % 2 ? "marker" : "plain"));
        }
    }
    const auto measured = [&](const char* what, const std::string& code, double limit) {
        const auto start = std::chrono::steady_clock::now();
        const auto lines = report(code);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        std::printf("%s: %.0f ms\n", what, ms);
        if (xoj::test::SPEED_LIMITS) {
            EXPECT_LT(ms, limit) << what;
        }
        return lines;
    };
    EXPECT_EQ(measured("one property of each", R"(
        local kb = collectgarbage("count")
        local n = 0
        local all = xoj.document.elements()
        for _, e in ipairs(all) do if e.color then n = n + 1 end end
        report(n, #all)
        print(string.format("memory of Lua: %.1f MB", (collectgarbage("count") - kb) / 1024))
    )",
                       2000),
              Lines{"100010 100010"});
    EXPECT_EQ(measured("where each one is", R"(
        local n = 0
        for _, e in ipairs(xoj.document.elements()) do n = n + e.page.number * e.layer.number end
        report(n > 0)
    )",
                       3000),
              Lines{"true"});
    EXPECT_EQ(measured("an edit of half of them", R"(
        report(xoj.document.edit("Thinner", function()
            for _, e in ipairs(xoj.document.elements{ kind = "stroke" }) do
                if e.tool == "highlighter" then e.lineWidth = e.lineWidth / 2 end
            end
        end))
    )",
                       8000),
              Lines{"true"});
    EXPECT_EQ(measured("all of them to one layer", R"(
        report(xoj.document.edit("Together", function()
            local target = xoj.document.page(1):layer(1)
            for _, e in ipairs(xoj.document.elements{ kind = "stroke" }) do e:moveTo(target) end
        end))
        report(#xoj.document.page(1):layer(1):elements())
    )",
                       8000),
              (Lines{"true", "100005"}));
    EXPECT_EQ(measured("turn their order around", R"(
        report(xoj.document.edit("Around", function()
            local all = xoj.document.page(1):layer(1):elements()
            for i = #all, 1, -1 do all[i]:moveTo(all[i].layer) end
        end))
    )",
                       8000),
              Lines{"true"});
}

}  // namespace

// ---- What a plugin keeps in the document

namespace {
/// Loads what was saved, as another start of the program does
std::shared_ptr<Document> reopened(const Document& doc, std::vector<std::string>* messages = nullptr) {
    xoj::test::TempDir dir;
    std::ofstream(dir / "again.xopp", std::ios::binary) << saved(doc);
    // The document tells the DocumentHandler of the loader what happens
    const auto loader = std::make_shared<LoadHandler>(messages);
    return {loader->loadDocument(dir / "again.xopp").release(), [loader](Document* d) { delete d; }};
}

struct Program {
    explicit Program(std::shared_ptr<Document> opened, const std::string& plugin = "test"):
            doc(std::move(opened)),
            undoRedo(*doc, nullptr),
            editor(*doc, undoRedo, work),
            script(*doc, editor, nullptr, plugin) {}
    std::shared_ptr<Document> doc;
    Work work;
    UndoRedoHandler undoRedo;
    DocumentEditor editor;
    Script script;
};
}  // namespace

TEST_F(DocumentApiTest, dataAreKeptOnEverythingInOneStep) {
    const std::string code = R"(
        local d = xoj.document
        local page = d.page(1)
        local layer = page:layer(1)
        local e = layer:elements()[1]
        report(d.data, page.data, layer.data, e.data)
        report(d.edit("Remember", function()
            d.data = { version = 1 }
            page.data = { "week 3", "physics" }
            layer.data = true
            e.data = "exam"
            report(d.data.version, page.data[2], layer.data, e.data)
        end))
        report(d.data.version, page.data[2], layer.data, e.data)
    )";
    EXPECT_EQ(report(code), (Lines{"nil nil nil nil", "1 physics true exam", "true", "1 physics true exam"}));
    const std::string after = saved(doc);
    EXPECT_NE(after.find(R"(fileversion="8" plugin.test="{&quot;version&quot;:1}")"), std::string::npos)
            << after.substr(0, 300);
    EXPECT_NE(after.find(R"(plugin.test="[&quot;week 3&quot;,&quot;physics&quot;]")"), std::string::npos);
    EXPECT_NE(after.find(R"(plugin.test="true")"), std::string::npos);
    EXPECT_NE(after.find(R"(plugin.test="&quot;exam&quot;")"), std::string::npos);

    undoRedo.undo();
    EXPECT_FALSE(undoRedo.canUndo());
    EXPECT_EQ(saved(doc), before);
    undoRedo.redo();
    EXPECT_EQ(saved(doc), after);

    EXPECT_EQ(report(R"(
        local d = xoj.document
        report(d.edit("Forget", function()
            d.data = nil
            d.page(1).data = nil
            d.page(1):layer(1).data = nil
            d.elements()[1].data = nil
        end))
        report(d.data, d.page(1).data, d.page(1):layer(1).data, d.elements()[1].data)
    )"),
              (Lines{"true", "nil nil nil nil"}));
    EXPECT_EQ(saved(doc), before) << "with the last one gone it is an ordinary file again";
}

TEST_F(DocumentApiTest, dataNeedAnEditAndSetNothingWhichIsThere) {
    for (const char* thing:
         {"xoj.document", "xoj.document.page(1)", "xoj.document.page(1):layer(1)", "xoj.document.elements()[1]"}) {
        expectError(std::string("local t = ") + thing + " t.data = 1", "changes are made inside of xoj.document.edit");
        const std::string set = std::string("xoj.document.edit('Set', function() local t = ") + thing;
        EXPECT_EQ(report("report(" + set + " t.data = nil end))"), (Lines{"false"})) << thing;
        expectNothingHappened();
        EXPECT_EQ(report("report(" + set + " t.data = { a = 1, b = 2 } end))"), (Lines{"true"})) << thing;
        const std::string now = saved(doc);
        EXPECT_EQ(report("report(" + set + " t.data = { b = 2, a = 1 } end))"), (Lines{"false"})) << thing;
        EXPECT_EQ(report("report(" + set + " t.data = 5 t.data = { a = 1, b = 2 } end))"), (Lines{"false"})) << thing;
        EXPECT_EQ(report("report(" + set + " t.data = 5 return false end))"), (Lines{"false"})) << thing;
        expectEditError(std::string("local t = ") + thing + " t.data = 5 error('stop')", "stop");
        EXPECT_EQ(saved(doc), now) << thing;
        undoRedo.undo();
        EXPECT_FALSE(undoRedo.canUndo());
        events = 0;
    }
}

TEST_F(DocumentApiTest, dataAreReadAsTheyWereWritten) {
    EXPECT_EQ(report(R"(
        local values = {
            "text", "'\"\\ \0 \n \t \127 é ไทย 𝄞 \u{FFFE} \u{FFFF} <&>", 0, -1, math.maxinteger, math.mininteger,
            0.1, 1/3, 3.0, -0.0, 1e300, 5e-324, true, false, {}, { {} }, { a = {} },
            { 1, 2.0, "x", false }, { [""] = 1, ["ä b"] = { 1, { c = 2 } } },
        }
        local function same(a, b)
            if math.type(a) ~= math.type(b) or type(a) ~= type(b) then return false end
            if type(a) ~= "table" then return a == b and tostring(a) == tostring(b) end
            for k in pairs(a) do if not same(a[k], b[k]) then return false end end
            for k in pairs(b) do if a[k] == nil then return false end end
            return true
        end
        local e = xoj.document.elements()[1]
        for i, value in ipairs(values) do
            xoj.document.edit("Set", function() e.data = value end)
            if not same(e.data, value) then report("not the same", i) end
        end
        local keys = {}
        for i = 1, 200 do keys["k" .. i] = i end
        xoj.document.edit("Set", function() e.data = keys end)
        report(same(e.data, keys))
        local d = e.data
        d.k1 = "changed"
        report(e.data.k1)
    )"),
              (Lines{"true", "1"}));
    // Saved, loaded and saved again: the same bytes
    const std::string once = saved(doc);
    std::vector<std::string> messages;
    EXPECT_EQ(saved(*reopened(doc, &messages)), once);
    EXPECT_TRUE(messages.empty());
}

TEST_F(DocumentApiTest, theTextInTheFileIsAlwaysTheSame) {
    run(R"(xoj.document.edit("Set", function()
        xoj.document.data = { b = 1, a = { 1.0, 0.1, 1e300, "\n\"" }, B = {}, ["ä"] = false, [""] = -0.0 }
    end))");
    const std::string expected = "plugin.test=\"{&quot;&quot;:-0.0,&quot;B&quot;:{},&quot;a&quot;:[1.0,0.1,1e+300,&"
                                 "quot;\\u000a\\&quot;&quot;],"
                                 "&quot;b&quot;:1,&quot;ä&quot;:false}\"";
    EXPECT_NE(saved(doc).find(expected), std::string::npos) << saved(doc).substr(0, 400);
}

TEST_F(DocumentApiTest, whatCannotBeKeptIsAnError) {
    const std::vector<std::pair<const char*, const char*>> wrong = {
            {"0/0", "NaN"},
            {"1/0", "infinity"},
            {"print", "a function cannot be stored"},
            {"xoj.document.page(1)", "a userdata cannot be stored"},
            {"{ 1, nil, 3 }", "gaps"},
            {"{ 1, a = 2 }", "both numbers and texts"},
            {"{ [1.5] = 1 }", "keys"},
            {"'\\xff'", "UTF-8"},
            {"(function() local t = {} t.t = t return t end)()", "contains itself"},
            {"(function() local t = {} for i = 1, 40 do t = { t } end return t end)()", "nested"},
            {"('x'):rep(64 * 1024)", "64 KB"},
            {"('\\0'):rep(20000)", "64 KB"},
    };
    for (const auto& [value, words]: wrong) {
        for (const char* thing:
             {"xoj.document", "xoj.document.page(1)", "xoj.document.page(1):layer(1)", "xoj.document.elements()[1]"}) {
            const std::string code = std::string("local t = ") + thing + " t.data = " + value;
            expectEditError(code, words);
            expectEditError(code, "\"data\": ");
        }
    }
    expectNothingHappened();
}

TEST_F(DocumentApiTest, dataBelongToOnePlugin) {
    const auto mine = newScript("a_b");
    const auto other = newScript("a b");
    EXPECT_EQ(mine->run("xoj.document.edit('Set', function() xoj.document.elements()[1].data = 'mine' end)"), "");
    EXPECT_EQ(other->report(
                      "local e = xoj.document.elements()[1] report(e.data, #xoj.document.elements{hasData = true})"),
              (Lines{"nil 0"}));
    EXPECT_EQ(other->run("xoj.document.edit('Set', function() xoj.document.elements()[1].data = 'other' end)"), "");
    EXPECT_EQ(other->run("xoj.document.edit('Set', function() xoj.document.elements()[1].data = nil end)"), "");
    EXPECT_EQ(mine->report("report(xoj.document.elements()[1].data)"), (Lines{"mine"}));
    // Under the same id it is the same plugin
    EXPECT_EQ(newScript("a_b")->report("report(xoj.document.elements()[1].data)"), (Lines{"mine"}));
    // An id which is a path says who the user is, and one which is too long would not be read again
    for (const std::string& id:
         {std::string("/home/somebody/plugins/x"), std::string("C:\\Users\\x"), std::string(300, 'x')}) {
        const auto script = newScript(id);
        EXPECT_EQ(script->report("report(xoj.document.data)"), (Lines{"nil"}));
        EXPECT_NE(script->run("xoj.document.edit('Set', function() xoj.document.data = 1 end)").find("id of its own"),
                  std::string::npos);
    }
}

TEST_F(DocumentApiTest, elementsWithDataAreFound) {
    EXPECT_EQ(report(R"(
        local d = xoj.document
        local first, second = d.page(1), d.page(2)
        d.edit("Set", function()
            first:elements()[2].data = false
            second:elements{ kind = "stroke" }[1].data = {}
            local new = first:layer(1):insert{ kind = "text", text = "new", x = 1, y = 1, data = { n = 1 } }
            report(#d.elements{ hasData = true }, new.data.n)
        end)
        local all, with, without = d.elements(), d.elements{ hasData = true }, d.elements{ hasData = false }
        report(#with, #all == #with + #without)
        report(#d.elements{ hasData = true, kind = "stroke" }, #first:elements{ hasData = true },
               #first:elements{ hasData = true, layer = 2 }, #second:layer(1):elements{ hasData = true })
        report(pcall(d.elements, { hasData = 1 }))
    )"),
              (Lines{"3 1", "3 true", "1 2 0 1", "false \"hasData\" is true or false"}));
}

TEST_F(DocumentApiTest, dataGoWithCopiesAndWhatIsGoneIsStale) {
    EXPECT_EQ(report(R"(
        local d = xoj.document
        local page, layer
        d.edit("New", function()
            page = d.insertPage()
            layer = page:insertLayer()
            page.data, layer.data = "page", "layer"
            local other = page:insertLayer()
            other.data = "gone"
            other:remove()
            report(pcall(function() return other.data end))
            report(pcall(function() other.data = 1 end))
        end)
        report(page.data, layer.data)
        d.edit("Move", function() layer:move(1) page:move(1) layer:insert{ kind = "text", text = "x" } end)
        report(d.page(1).data, layer.data)
        d.edit("Remove", function() page:remove() end)
        report(pcall(function() return page.data end))
        report(pcall(function() return layer.data end))
    )"),
              (Lines{"false script:11: this layer is not in the document (any more)",
                     "false script:12: \"data\": this layer is not in the document (any more)", "page layer",
                     "page layer", "false script:18: this page is not in the document (any more)",
                     "false script:19: this layer is not in the document (any more)"}));
    undoRedo.undo();
    EXPECT_EQ(report("report(xoj.document.page(1).data)"), (Lines{"page"}));
    undoRedo.undo();
    undoRedo.undo();
    EXPECT_EQ(saved(doc), before);
}

TEST_F(DocumentApiTest, brokenDataStayUntilThePluginDecides) {
    const std::vector<std::string> broken = {"",
                                             "{",
                                             R"({"a":1,"a":2})",
                                             "NaN",
                                             "{'a':1}",
                                             "[1,]",
                                             "1 2",
                                             "1e999",
                                             "\"\\ud800\"",
                                             std::string(64 * 1024, '['),
                                             std::string(32 * 1024, '[') + std::string(32 * 1024, ']')};
    Layer& layer = *doc.getPage(0)->getLayers()[0];
    for (const std::string& text: broken) {
        layer.getElements()[0]->setExtras(xoj::Extras({{"plugin.test", text}}));
        const auto again = reopened(doc);
        EXPECT_EQ(again->getPage(0)->getLayers()[0]->getElements()[0]->getExtras().get().at(0).second, text);
        EXPECT_EQ(saved(*again), saved(doc));

        const Lines lines = report(R"(
            local e = xoj.document.elements{ hasData = true }[1]
            local ok, problem = pcall(function() return e.data end)
            report(ok, problem:match('"data": what is stored is broken: .') ~= nil)
            xoj.document.edit("Color", function() e.color = (e.color + 1) % 0x1000000 end)
            report((pcall(function() return e.data end)))
        )");
        EXPECT_EQ(lines, (Lines{"false true", "false"})) << text.substr(0, 20);
        EXPECT_EQ(layer.getElements()[0]->getExtras().get().at(0).second, text);
    }
    EXPECT_EQ(report(R"(
        local e = xoj.document.elements{ hasData = true }[1]
        xoj.document.edit("New data", function() e.data = "good" end)
        report(e.data)
    )"),
              (Lines{"good"}));
}

TEST_F(DocumentApiTest, dataOfADocumentHaveALimit) {
    EXPECT_EQ(report(R"(
        local d = xoj.document
        local big = ("x"):rep(60000)
        local made = {}
        report(d.edit("Fill", function()
            local layer = d.page(1):layer(1)
            for i = 1, 40 do
                local e = layer:insert{ kind = "text", text = "x" }
                local ok, problem = pcall(function() e.data = big end)
                if not ok then report(i, problem:match("1 MB")) break end
                made[i] = e
            end
            -- Smaller is possible, and gives room
            made[1].data = nil
            d.data = big
            report(pcall(function() d.page(1).data = big end))
        end))
        report(#d.elements{ hasData = true })
    )"),
              (Lines{"18 1 MB",
                     "false script:16: \"data\": one value may take 64 KB, and all data of a plugin in a document 1 MB",
                     "true", "16"}));
    // Another plugin has room of its own
    EXPECT_EQ(newScript("other")->run("xoj.document.edit('Set', function() xoj.document.data = ('x'):rep(60000) end)"),
              "");
    // The user can copy more than that. Then it can only become less
    Layer& layer = *doc.getPage(0)->getLayers()[0];
    for (int i = 0; i < 3; ++i) {
        layer.addElement(writeTo(layer), layer.getElements().back()->clone());
        layer.getElements().back()->setExtras(layer.getElements()[4]->getExtras());
    }
    EXPECT_EQ(
            report(R"(
        local d = xoj.document
        d.edit("Set", function()
            d.data = ("y"):rep(59000)
            report(pcall(function() d.data = ("y"):rep(59001) end))
        end)
    )"),
            (Lines{"false script:5: \"data\": one value may take 64 KB, and all data of a plugin in a document 1 MB"}));
}

TEST_F(DocumentApiTest, dataOfTooManyPluginsAreNotWritten) {
    xoj::Extras::List list;
    for (int i = 0; i < 64; ++i) {
        list.emplace_back("plugin.p" + std::to_string(i), "1");
    }
    Element& e = *doc.getPage(0)->getLayers()[0]->getElements()[0];
    e.setExtras(xoj::Extras(list));
    expectEditError("xoj.document.elements()[1].data = 1", "too many plugins");
    EXPECT_EQ(newScript("p7")->run("xoj.document.edit('Set', function() xoj.document.elements()[1].data = 2 end)"), "");
}

TEST_F(DocumentApiTest, openTextAndRefusedDataDoNotCount) {
    Layer& layer = *doc.getPage(0)->getLayers()[0];
    work.open =
            WorkInProgress::OpenText{doc.getPage(0)->getId(), layer.getId(), layer.getElements()[1]->getElementId()};
    EXPECT_EQ(report(R"(
        local open, other = xoj.document.elements()[2], xoj.document.elements()[1]
        report(xoj.document.edit("Set", function() open.data = 1 end))
        report(xoj.document.edit("Set", function()
            pcall(function() open.data = 1 end)
            other.data = 1
        end))
        report(open.data, other.data)
    )"),
              (Lines{"nil busy", "true", "nil 1"}));
}

// The acceptance of the plan: "color by tag"
TEST_F(DocumentApiTest, colorByTag) {
    const std::string plugin = R"(
        function tagSelected(tag)
            return xoj.document.edit("Tag as " .. tag, function()
                for _, e in ipairs(xoj.document.selection()) do e.data = { tag = tag } end
            end)
        end
        function colorTagged(tag, color)
            return xoj.document.edit("Color " .. tag, function()
                for _, e in ipairs(xoj.document.elements{ kind = "stroke", hasData = true }) do
                    if e.data.tag == tag then e.color = color end
                end
            end)
        end
    )";
    const auto& elements = doc.getPage(0)->getLayers()[0]->getElements();
    window.selection = {elements[0]->getElementId(), elements[2]->getElementId()};
    EXPECT_EQ(report(plugin + "report(tagSelected('exam'))"), (Lines{"true"}));

    // Another start of the program, and one without the plugin in between
    Program without(reopened(doc), "another");
    EXPECT_EQ(without.script.report("report(#xoj.document.elements{ hasData = true })"), (Lines{"0"}));
    Program again(reopened(*without.doc));
    const std::string opened = saved(*again.doc);
    EXPECT_EQ(again.script.report(plugin + R"(
        report(colorTagged("exam", 0x00aa00))
        report(colorTagged("other", 0xff0000))
        for _, e in ipairs(xoj.document.page(1):layer(1):elements()) do report(e.kind, e.color == 0x00aa00) end
    )"),
              (Lines{"true", "false", "stroke true", "text false", "stroke true"}));
    again.undoRedo.undo();
    EXPECT_FALSE(again.undoRedo.canUndo()) << "one step";
    EXPECT_EQ(saved(*again.doc), opened);
}

TEST_F(DocumentApiTest, fiftyThousandTagsAreNoTrouble) {
    Layer& layer = *doc.getPage(0)->getLayers()[0];
    for (int i = 0; i < 50'000; ++i) {
        layer.addElement(writeTo(layer), xoj::test::makeElement("pen"));
    }
    const auto measured = [](const char* what, double limit, const std::function<void()>& run) {
        const auto start = std::chrono::steady_clock::now();
        run();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        std::cout << "MEASURE " << what << ": " << ms << " ms\n";
        if (xoj::test::SPEED_LIMITS) {
            EXPECT_LT(ms, limit) << what;
        }
    };
    std::shared_ptr<Document> again;
    measured("save without", 20000, [&] { saved(doc); });
    measured("load without", 20000, [&] { again = reopened(doc); });
    measured("set", 10000, [&] {
        EXPECT_EQ(run("xoj.document.edit('Set', function() for _, e in ipairs(xoj.document.elements{kind='stroke'}) do "
                      "e.data = { tag = 'exam' } end end)"),
                  "");
    });
    measured("find and read", 10000, [&] {
        EXPECT_EQ(report("local n = 0 for _, e in ipairs(xoj.document.elements{hasData=true}) do "
                         "if e.data.tag == 'exam' then n = n + 1 end end report(n > 50000)"),
                  (Lines{"true"}));
    });
    measured("save with", 20000, [&] { saved(doc); });
    measured("save and load with", 40000, [&] { again = reopened(doc); });
    EXPECT_EQ(saved(*again), saved(doc));
}

// ---- Many pages, and who reads while it is told

TEST_F(DocumentApiTest, manyPagesAreOneStep) {
    EXPECT_EQ(report(R"(
        local d = xoj.document
        d.edit("Pages", function()
            for i = 1, 500 do
                local page = d.insertPage(1 + i, { width = 100 + i })
                page:layer(1):insert{ kind = "text", text = "page " .. i, x = 5, y = 5 }
            end
        end)
        report(d.pageCount(), d.page(2).width, d.page(501).width, d.page(501):elements()[1].text, d.page(502).width)
    )"),
              Lines{"502 101.0 600.0 page 500 500.0"});
    expectOneStep();
}

TEST_F(DocumentApiTest, whoIsToldOfAnEditReadsTheDocumentAsItIsNow) {
    struct Reads: DocumentListener {
        Reads(DocumentHandler& handler, ScriptDocument& document): document(document) { registerListener(&handler); }
        ~Reads() override { unregisterListener(); }
        void pageInserted(size_t, const PageRef& page) override {
            ++told;
            EXPECT_EQ(document.getEdit(), nullptr) << "the edit is over";
            EXPECT_EQ(document.getPages().size(), 4U);
            EXPECT_TRUE(document.hasPage(page->getId()));
        }
        ScriptDocument& document;
        int told = 0;
    } reads(handler, script->document);
    EXPECT_EQ(run("xoj.document.edit('Two', function() xoj.document.insertPage() xoj.document.insertPage() end)"), "");
    EXPECT_EQ(reads.told, 2);
}

// ---- Several documents

namespace {
/// A document which only a job has
struct OwnDocument {
    OwnDocument(ScriptDocuments& all, std::unique_ptr<Document> document):
            owned(std::move(document)), script(doc, editor, nullptr, "test") {
        doc.setShared();
        registration = all.add(script);
    }
    /// With a page of this width
    OwnDocument(ScriptDocuments& all, double width): OwnDocument(all, withPage(width)) {}

    static std::unique_ptr<Document> withPage(double width) {
        auto doc = std::make_unique<Document>(nullptr);
        auto page = newPage({"pen"}, {"text"});
        page->setSize(writeTo(*page), width, 100);
        doc->addPage(writeTo(*doc), page);
        return doc;
    }

    std::unique_ptr<Document> owned;
    Document& doc = *owned;
    UndoRedoHandler undoRedo{doc, nullptr};
    Work work;
    DocumentEditor editor{doc, undoRedo, work};
    ScriptDocument script;
    xoj::util::Registration registration;
};
}  // namespace

TEST_F(DocumentApiTest, aDocumentIsFoundByItsNumberUntilItIsGone) {
    ScriptDocuments& all = script->documents;
    EXPECT_EQ(all.find(script->document.getNumber()), &script->document);
    std::optional<OwnDocument> one(std::in_place, all, 10);
    const auto number = one->script.getNumber();
    {
        const OwnDocument two(all, 20);
        EXPECT_EQ(all.find(number), &one->script);
        EXPECT_EQ(all.find(two.script.getNumber()), &two.script);
        // Another plugin has nothing of it
        const auto other = newScript("other");
        EXPECT_EQ(other->documents.find(number), nullptr);
        EXPECT_EQ(other->documents.find(script->document.getNumber()), nullptr);
    }
    EXPECT_EQ(ScriptDocument::of(script->L), &script->document) << "xoj.document stays the open one";
    one.reset();
    EXPECT_EQ(all.find(number), nullptr);
    one.emplace(all, 30);
    EXPECT_NE(one->script.getNumber(), number) << "a number never means another document";
    EXPECT_EQ(all.find(number), nullptr);
}

TEST_F(DocumentApiTest, aRegistrationMayOutliveTheScript) {
    auto other = newScript("other");
    const OwnDocument own(other->documents, 10);
    other.reset();
}

TEST_F(DocumentApiTest, anOpenEditOfAnotherDocumentLeavesTheOpenOneAlone) {
    OwnDocument own(script->documents, 10);
    ScriptDocument& other = own.script;
    ASSERT_EQ(other.begin("Import"), EditResult::DONE);
    const PageId page = other.getPages().at(0);
    const LayerId layer = other.getLayers(page).at(0);
    EXPECT_EQ(window.settled, 0) << "the user writes in the other one";

    // Between two slices of a job the script changes what is in the window
    EXPECT_EQ(run("xoj.document.edit('Edit', function() xoj.document.page(1).width = 50 end)"), "");
    EXPECT_EQ(other.edit("Nested", [] { return true; }), EditResult::NESTED);
    ASSERT_NE(other.getEdit(), nullptr) << "that did not end it";

    EXPECT_NE(other.getEdit()->insert(layer, xoj::test::makeElement("text")), ElementId::NONE);
    EXPECT_EQ(other.setData(page, "1"), ScriptDocument::DataSet::DONE);
    std::vector<ElementId> ids;
    other.listElements(layer, {}, ids);
    EXPECT_EQ(ids.size(), 2U);
    EXPECT_FALSE(script->document.hasPage(page));
    EXPECT_EQ(own.doc.getPage(0)->getLayers()[0]->getElementsView().size(), 1U);

    EXPECT_EQ(other.finish(), EditResult::DONE);
    EXPECT_EQ(other.getEdit(), nullptr);
    EXPECT_EQ(other.getData(page).text, "1");
    EXPECT_EQ(other.getPosition(ids[1]), 1U);
    EXPECT_TRUE(own.undoRedo.canUndo());
    expectOneStep();  // of the one in the window
}

TEST_F(DocumentApiTest, aDocumentGoesWhileItsEditIsOpen) {
    std::optional<OwnDocument> own(std::in_place, script->documents, 10);
    ASSERT_EQ(own->script.begin("Import"), EditResult::DONE);
    own->script.getEdit()->setPageSize(own->script.getPages().at(0), {1, 1});
    own.reset();

    own.emplace(script->documents, 10);
    ASSERT_EQ(own->script.begin("Import"), EditResult::DONE);
    own->script.getEdit()->setPageSize(own->script.getPages().at(0), {1, 1});
    own->script.cancel();
    own->script.cancel();
    EXPECT_EQ(own->script.getEdit(), nullptr);
    EXPECT_EQ(own->doc.getPage(0)->getWidth(), 10);
    EXPECT_EQ(own->script.edit("Edit", [] { return true; }), EditResult::NOTHING);
}

/// As an import which was made into a document of its own is put into the open one
TEST_F(DocumentApiTest, allPagesOfAnotherDocumentComeInOneStep) {
    OwnDocument own(script->documents, 10);
    ASSERT_EQ(own.script.begin("Import"), EditResult::DONE);
    for (int i = 1; i < 500; ++i) {
        own.script.getEdit()->insertPage(newPage({"pen"}, {"text"}), static_cast<size_t>(i));
    }
    ASSERT_EQ(own.script.finish(), EditResult::DONE);
    std::vector<PageRef> made;
    for (size_t i = 0; i < own.doc.getPageCount(); ++i) {
        made.push_back(own.doc.getPage(i));
    }
    const auto insert = [&] {
        return script->document.edit("Insert", [&] { return script->document.getEdit()->insertPages(made, 1); });
    };
    EXPECT_EQ(insert(), EditResult::CANCELLED) << "they belong to the other one";
    expectNothingHappened();
    EXPECT_TRUE(own.script.hasPage(made[0]->getId()));
    own.undoRedo.clearContents();
    own.doc.clear(writeTo(own.doc));
    EXPECT_EQ(insert(), EditResult::DONE);
    EXPECT_EQ(report("local p = xoj.document.pages() report(#p, p[2].width, #p[501]:elements())"), Lines{"502 10.0 2"});
    EXPECT_FALSE(own.script.hasPage(made[0]->getId()));
    expectOneStep();
}

/// The copy of an export: the ids of pages, layers and elements are the same in both
TEST_F(DocumentApiTest, theOpenDocumentStaysApartFromItsCopy) {
    OwnDocument own(script->documents, doc.copyForOutput());
    ASSERT_EQ(own.doc.getPage(0)->getId(), doc.getPage(0)->getId());
    ASSERT_EQ(own.doc.getPage(0)->getLayers()[0]->getElementsView().front()->getElementId(),
              at(0, 0, 0).getElementId());
    const std::string copy = saved(own.doc);
    ASSERT_EQ(own.script.begin("Import"), EditResult::DONE);
    EXPECT_EQ(report(R"(
        local d = xoj.document
        local page = d.page(1)
        local e = page:elements()[1]
        report(page == d.page(1), page == d.page(2), e.page == page, e.layer == page:layer(1), e.layer.page == page)
        report(#d.pages(), #page:elements{ layer = page:layer(1) }, page:exists(), e:exists())
        report(d.edit("Edit", function()
            page.width = 50
            e:moveTo(d.page(2):layer(1))
            d.page(2).data = 5
            page:layer(2):insert{ kind = "text", text = "new" }
        end))
        report(page.width, e.page == d.page(2), d.page(2).data)
    )"),
              (Lines{"true false true true true", "2 3 true true", "true", "50.0 true 5"}));
    EXPECT_EQ(own.script.finish(), EditResult::NOTHING) << "the edit of the copy has got nothing of it";
    EXPECT_EQ(saved(own.doc), copy);
    EXPECT_FALSE(own.undoRedo.canUndo());
    expectOneStep();
}

// ---- Pictures

namespace {
/// A PNG file of one color, as its bytes
std::string pngOf(int width, int height, double red = 1) {
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    cairo_t* cr = cairo_create(surface);
    cairo_set_source_rgb(cr, red, 0, 0);
    cairo_paint(cr);
    cairo_destroy(cr);
    std::string bytes;
    cairo_surface_write_to_png_stream(
            surface,
            [](void* to, const unsigned char* data, unsigned int length) {
                static_cast<std::string*>(to)->append(reinterpret_cast<const char*>(data), length);
                return CAIRO_STATUS_SUCCESS;
            },
            &bytes);
    cairo_surface_destroy(surface);
    return bytes;
}
}  // namespace

TEST_F(DocumentApiTest, aPictureOfAFileIsReadOrSaysWhatIsWrong) {
    const fs::path folder = script->plugin.folder;
    std::ofstream(folder / "stamp.png", std::ios::binary) << pngOf(40, 20);
    std::ofstream(folder / "half.png", std::ios::binary) << pngOf(40, 20).substr(0, 50);
    std::ofstream(folder / "text.png", std::ios::binary) << "not a picture";
    EXPECT_EQ(report("local p = xoj.image('stamp.png') report(p.width, p.height, p.other, p[1])"),
              Lines{"40 20 nil nil"});
    EXPECT_EQ(report(R"(
        local p = xoj.image("stamp.png", {})
        report(xoj.document.edit("Stamp", function()
            local e = xoj.document.page(1):layer(1):insert{ kind = "image", image = p, x = 1, y = 2, width = 80, height = 10 }
            report(e.kind, e.x, e.y, e.width, e.height)
        end))
    )"),
              (Lines{"image 1.0 2.0 80.0 10.0", "true"}));
    expectError("xoj.image('none.png')", "there is no picture \"none.png\"");
    expectError("xoj.image('half.png')", "\"half.png\": the picture cannot be read");
    expectError("xoj.image('text.png')", "\"text.png\": only PNG and JPEG pictures can be used");
    expectError("xoj.image()", "string expected, got nil");
    expectError("xoj.image('stamp.png', 5)", "table expected, got number");
    expectOneStep();
}

TEST_F(DocumentApiTest, aPictureIsMadeOfBytes) {
    const std::string png = pngOf(40, 20);
    std::ofstream(script->plugin.folder / "stamp.png", std::ios::binary) << png;
    lua_pushlstring(script->L, png.data(), png.size());
    lua_setglobal(script->L, "png");
    EXPECT_EQ(report(R"(
        local a, b = xoj.image{ bytes = png }, xoj.image("stamp.png")
        report(a.width, a.height, a.format, a.bytes == png)
        report(b.width, b.height, b.format, b.bytes == png)
        xoj.document.edit("Stamp", function()
            xoj.document.page(1):layer(1):insert{ kind = "image", image = a, x = 1, y = 2, width = 80, height = 10 }
        end)
    )"),
              (Lines{"40 20 png true", "40 20 png true"}));
    EXPECT_EQ(static_cast<const Image&>(at(0, 0, 3)).getBinaryData(), png);
    expectOneStep();

    expectError("xoj.image{}", "\"bytes\" must be a text, the content of a picture file");
    expectError("xoj.image{ bytes = 5 }", "\"bytes\" must be a text");
    expectError("xoj.image{ bytes = png, onReady = print }", "there is no option \"onReady\" beside \"bytes\"");
    expectError("xoj.image{ bytes = png, [1] = 5 }", "there is no option \"number\" beside \"bytes\"");
    expectError("xoj.image{ bytes = '' }", "\"bytes\": only PNG and JPEG pictures can be used");
    expectError("xoj.image{ bytes = 'GIF89a' }", "\"bytes\": only PNG and JPEG pictures can be used");
    expectError("xoj.image{ bytes = png:sub(1, 50) }", "\"bytes\": the picture cannot be read");
    expectError("xoj.image{ bytes = ('x'):rep(16 * 1024 * 1024 + 1) }",
                "\"bytes\" cannot be used: a picture file has at most 16 MiB");
    // A header which claims 100000 x 100000 pixels
    expectError("xoj.image{ bytes = png:sub(1, 16) .. ('\\0\\1\\x86\\xa0'):rep(2) .. png:sub(25) }",
                "\"bytes\" cannot be used: a picture has at most 16 megapixels");
}

TEST_F(DocumentApiTest, thePictureOfAnElementIsReadAndReplaced) {
    const std::string first = pngOf(40, 20), second = pngOf(10, 30, 0.5);
    for (const auto& [name, bytes]: {std::pair("first", first), std::pair("second", second)}) {
        lua_pushlstring(script->L, bytes.data(), bytes.size());
        lua_setglobal(script->L, name);
    }
    ASSERT_EQ(run(R"(
        xoj.document.edit("Stamp", function()
            e = xoj.document.page(1):layer(1):insert{
                kind = "image", image = xoj.image{ bytes = first }, x = 1, y = 2, width = 80, height = 10 }
        end)
    )"),
              "");
    undoRedo.clearContents();
    before = saved(doc);
    EXPECT_EQ(report(R"(
        report(e.image.width, e.image.height, e.image.format, e.image.bytes == first)
        report(xoj.document.edit("Same", function() e.image = e.image end))
        local old = e.image
        report(xoj.document.edit("Other", function()
            e.image = xoj.image{ bytes = second }
            report(e.image.bytes == second)
        end))
        report(e.image.width, e.image.height, e.image.bytes == second, old.bytes == first)
        report(e.x, e.y, e.width, e.height)
        for _, other in ipairs(xoj.document.elements()) do
            if other.kind ~= "image" then report(other.image) break end
        end
    )"),
              (Lines{"40 20 png true", "false", "true", "true", "10 30 true true", "1.0 2.0 80.0 10.0", "nil"}));
    expectOneStep();
    EXPECT_EQ(static_cast<const Image&>(at(0, 0, 3)).getNaturalSize().height, 30);

    // Of one element for another
    EXPECT_EQ(report(R"(
        xoj.document.edit("Copy", function()
            local other = xoj.document.page(2):layer(1):insert{
                kind = "image", image = e.image, x = 0, y = 0, width = 5, height = 15 }
            report(other.image.bytes == second, other.image.width, other.image.height, other.width)
        end)
    )"),
              Lines{"true 10 30 5.0"});
    EXPECT_EQ(static_cast<const Image&>(at(1, 0, 2)).getSharedData(),
              static_cast<const Image&>(at(0, 0, 3)).getSharedData())
            << "the bytes are there once";

    expectEditError("e.image = 5", "\"image\": must be a picture, from xoj.image() or of an element");
    expectEditError("e.image = false", "\"image\": must be a picture");
    expectEditError("xoj.document.page(1):elements()[1].image = e.image", "\"image\": this stroke has none");
    expectError("e.image = e.image", "changes are made inside of xoj.document.edit");
}

/// A document can have pictures which a plugin could not load: they are read and copied as they are, but not shown
TEST_F(DocumentApiTest, aPictureOfAnotherFormatIsReadAndCopied) {
    static constexpr unsigned char GIF[] = {'G', 'I', 'F', '8', '9', 'a', 3, 0,    2,    0, 0x80, 0,
                                            0,   255, 0,   0,   0,   0,   0, 0x2c, 0,    0, 0,    0,
                                            3,   0,   2,   0,   0,   2,   2, 0x84, 0x51, 0, 0x3b};
    const std::string gif(reinterpret_cast<const char*>(GIF), sizeof(GIF));
    {
        auto image = std::make_unique<Image>();
        image->setImage(gif);
        image->setNaturalSize({3, 2});
        const DocumentWrite write(doc);
        doc.getPage(0)->getLayers()[0]->addElement(write, std::move(image));
    }
    EXPECT_EQ(report(R"(
        e = xoj.document.elements{ kind = "image" }[1]
        report(e.image.format, e.image.width, e.image.height, #e.image.bytes)
        xoj.document.edit("Copy", function()
            local copy = e.layer:insert{ kind = "image", image = e.image, x = 9, y = 0, width = 3, height = 2 }
            report(copy.image.bytes == e.image.bytes)
        end)
    )"),
              (Lines{"gif 3 2 " + std::to_string(gif.size()), "true"}));
    // What shows it refuses it
    lua_State* L = script->L;
    ASSERT_EQ(luaL_dostring(L,
                            "return { kind = 'image', image = e.image, x = 0, y = 0, width = 3, height = 2 }, e.image"),
              LUA_OK);
    const auto expectRefused = [](const std::function<void()>& show) {
        try {
            show();
            ADD_FAILURE() << "it was taken";
        } catch (const xoj::plugin::ScriptError& e) {
            EXPECT_NE(std::string(e.what()).find("the picture of this element: only PNG and JPEG pictures can be used"),
                      std::string::npos)
                    << e.what();
        }
    };
    expectRefused([&] { xoj::plugin::api::decodingOf(L, *xoj::plugin::api::toImage(L, 2)); });
    lua_settop(L, 1);
    lua_createtable(L, 1, 0);
    lua_insert(L, 1);
    lua_rawseti(L, 1, 1);
    expectRefused([&] { xoj::plugin::readPreview(L, 1, {}); });
    lua_settop(L, 0);
}

TEST_F(DocumentApiTest, whatIsInsertedCanBeShownFirst) {
    const std::string png = pngOf(40, 20);
    lua_pushlstring(script->L, png.data(), png.size());
    lua_setglobal(script->L, "png");
    ASSERT_EQ(run(R"(
        xoj.document.edit("Insert", function()
            e = xoj.document.page(1):layer(1):insert{
                kind = "image", image = xoj.image{ bytes = png }, x = 1, y = 2, width = 80, height = 10 }
        end)
    )"),
              "");
    lua_State* L = script->L;
    ASSERT_EQ(luaL_dostring(L, "return { { kind = 'image', image = e.image, x = 3, y = 0, width = 20, height = 10, "
                               "                 link = 'https://example.org' },"
                               "         { kind = 'text', text = 'a', x = 0, y = 0, link = 'https://example.org' } }"),
              LUA_OK);
    const auto drawing = xoj::plugin::readPreview(L, 1, {});
    ASSERT_TRUE(drawing && *drawing);
    ASSERT_EQ((*drawing)->items().size(), 2U);
    EXPECT_EQ(*(*drawing)->items()[0].image, png);
    EXPECT_EQ((*drawing)->items()[0].box.width, 20);
    lua_settop(L, 0);
}

// ---- Links and the width of a text

TEST_F(DocumentApiTest, everyElementCanBeALink) {
    EXPECT_EQ(report(R"(
        local d = xoj.document
        local all = d.page(1):elements()
        report(all[1].link, d.page(2):elements{ kind = "link" }[1].link)
        report(d.edit("Link", function()
            for i, e in ipairs(all) do
                if i % 2 == 0 then e.link = d.page(2) else e.link = "https://example.org/a?b#c" end
            end
            d.page(1):layer(2):insert{ kind = "text", text = "new", link = "mailto:me@example.org" }
            d.page(1):layer(2):insert{ kind = "text", text = "new", link = false }
        end))
        report(all[1].link, all[2].link == d.page(2), all[2].link.number)
        report(d.page(1):elements()[#all + 1].link, d.page(1):elements()[#all + 2].link)
        report(d.edit("Same", function() for _, e in ipairs(d.elements()) do e.link = e.link end end))
    )"),
              (Lines{"false https://example.org", "true", "https://example.org/a?b#c true 2",
                     "mailto:me@example.org false", "false"}));
    EXPECT_TRUE(sameTarget(at(0, 0, 1).getLink(), std::make_shared<PageTarget>(doc.getPage(1)->getId())));
    expectOneStep();
    EXPECT_EQ(report("e = xoj.document.elements()[1] xoj.document.edit('No link', function() e.link = false end) "
                     "report(e.link, e:properties().link)"),
              Lines{"false nil"});
    EXPECT_EQ(at(0, 0, 0).getLink(), nullptr);
}

TEST_F(DocumentApiTest, aLinkToAPageIsTheOneOfTheFile) {
    // By its number, as the page is now in the edit
    EXPECT_EQ(report(R"(
        local d = xoj.document
        local e, first = d.elements()[1], d.page(1)
        d.edit("Link", function()
            d.insertPage(1)
            e.link = "#page=2"
            report(e.link == first, e.link.number)
            e.link = "#pages=2"
            report(e.link)
            e.link = d.page(3)
        end)
        local page = e.link
        report(page.number)
        d.edit("Delete", function() page:remove() end)
        report(e.link == page, e.link:exists())
    )"),
              (Lines{"true 2", "#pages=2", "3", "true false"}));
    expectEditError("xoj.document.elements()[1].link = '#page=9'", "\"link\": there is no page for \"#page=9\"");
    expectEditError("xoj.document.elements()[1].link = ''", "\"link\": an address is not empty");
    expectEditError("xoj.document.elements()[1].link = 'https://a\\nb'", "\"link\": an address is not empty");
    expectEditError("xoj.document.elements()[1].link = '\\xff'", "\"link\": must be valid UTF-8");
    for (const char* value: {"5", "true", "nil", "{}", "xoj.document.elements()[2]", "xoj.document.page(1):layer(1)"}) {
        expectEditError("xoj.document.elements()[1].link = " + std::string(value),
                        "\"link\": must be an address, a page, or false: no link");
    }
    expectEditError("xoj.document.page(1):layer(1):insert{ kind = 'text', text = 'a', link = 5 }",
                    "\"link\": must be an address");
    expectEditError("local p = xoj.document.insertPage() p:remove() xoj.document.elements()[1].link = p",
                    "\"link\": this page is not in the document (any more)");
    expectError("xoj.document.elements()[1].link = 'https://example.org'", "changes are made inside of");
}

TEST_F(DocumentApiTest, aTextIsWrapped) {
    EXPECT_EQ(report(R"(
        local d = xoj.document
        local e = d.page(1):elements{ kind = "text" }[1]
        local height = e.height
        report(e.wrap, d.page(1):elements{ kind = "stroke" }[1].wrap)
        report(d.edit("Wrap", function()
            e.wrap = 30
            new = d.page(2):layer(1):insert{ kind = "text", text = "some words here", x = 5, y = 6, wrap = 40 }
        end))
        report(e.wrap, e.width, e.height > height, new.wrap, new.width, new.x, new.y)
    )"),
              (Lines{"false nil", "true", "30.0 30.0 true 40.0 40.0 5.0 6.0"}));
    EXPECT_EQ(static_cast<const Text&>(at(0, 0, 1)).getWrap(), 30);
    expectOneStep();
    EXPECT_EQ(report(R"(
        xoj.document.edit("Wrap", function() new.wrap = false end)
        report(new.wrap)
    )"),
              Lines{"false"});
    EXPECT_EQ(static_cast<const Text&>(at(1, 0, 2)).getWrap(), Text::NO_WRAP);
    for (const char* value: {"0", "-1", "-5", "2000000"}) {
        expectEditError("new.wrap = " + std::string(value), "\"wrap\" of this text cannot be " + std::string(value));
    }
    expectEditError("new.wrap = true", "\"wrap\": must be a finite number");
    expectEditError("new.wrap = nil", "\"wrap\": nil is no value");
}

// ---- Handles know their document

namespace {
/// Gives the script the first page of this document as `name`, as a job does with its pages
void givePage(Script& script, ScriptDocument& document, const char* name) {
    xoj::plugin::api::pushPageHandle(script.L, document, document.getPages().at(0));
    lua_setglobal(script.L, name);
}
}  // namespace

TEST_F(DocumentApiTest, allThatIsFoundFromAPageIsOfItsDocument) {
    ASSERT_EQ(run("xoj.document.edit('Link', function() xoj.document.elements()[1].link = xoj.document.page(2) end)"),
              "");
    OwnDocument own(script->documents, doc.copyForOutput());
    givePage(*script, own.script, "copy");
    EXPECT_EQ(report(R"(
        local mine = xoj.document.page(1)
        report(copy.id == mine.id, copy == mine, tostring(copy) == tostring(mine))
        local function same(a, b) return a.id == b.id, a == b end
        report(same(copy.layerInUse, mine.layerInUse))
        report(same(copy:layer(2), mine:layer(2)))
        report(same(copy:layers()[1], mine:layers()[1]))
        local a, b = copy:elements()[1], mine:elements()[1]
        report(same(a, b))
        report(same(copy:layer(1):elements()[1], b))
        report(same(a.link, b.link))
        report(a.page == copy, a.layer == copy:layer(1), a.layer.page == copy, a == copy:elements()[1])
        report(b.page == mine, b.layer == mine:layer(1), b.layer.page == mine, a.link.number)
    )"),
              (Lines{"true false true", "true false", "true false", "true false", "true false", "true false",
                     "true false", "true true true true", "true true true 2"}));
}

TEST_F(DocumentApiTest, aHandleOfACopyChangesOnlyTheCopy) {
    OwnDocument own(script->documents, doc.copyForOutput());
    givePage(*script, own.script, "copy");
    ASSERT_EQ(own.script.begin("Import"), EditResult::DONE);
    const std::vector<std::string> changes = {
            "copy.width = 77",
            "copy.backgroundColor = 0x123456",
            "copy.data = 5",
            "copy:layer(1).data = 5",
            "e.data = 5",
            "e.color = 0x123456",
            "e.x = 99",
            "e.link = 'https://example.org'",
            "e:move(3, 3)",
            "e:moveTo(copy:layer(2))",
            "copy:elements{ kind = 'text' }[1]:replaceText('words', 'letters')",
            "copy:layer(2):insert{ kind = 'text', text = 'new', link = copy }",
            "copy:insertLayer():move(1)",
            "e:remove()",
            "copy:layer(1):remove()",
            "copy:move(2)",
            "copy:remove()",
    };
    ASSERT_EQ(run("e = copy:elements()[1]"), "");
    for (const auto& change: changes) {
        EXPECT_EQ(run(change), "") << change;
        // Also while the open one is edited
        EXPECT_EQ(report("report(xoj.document.edit('Edit', function() report(copy:exists()) end))"),
                  (Lines{change == "copy:remove()" ? "false" : "true", "false"}));
    }
    // The edit of the open one is not that of the copy
    xoj::plugin::api::pushPageHandle(script->L, own.script, own.script.getPages().at(0));
    lua_setglobal(script->L, "last");
    EXPECT_EQ(report("report(xoj.document.edit('Edit', function() last.height = 88 last:layer(1).data = 6 end), "
                     "last.height, last.number)"),
              Lines{"false 88.0 1"});
    expectNothingHappened();
    EXPECT_EQ(saved(own.doc), before) << "nor the copy, before the edit ends";
    EXPECT_EQ(own.script.finish(), EditResult::DONE);
    EXPECT_NE(saved(own.doc), before);
    EXPECT_EQ(own.doc.getPageCount(), 1U);
    EXPECT_EQ(own.doc.getPage(0)->getHeight(), 88);
    expectNothingHappened();

    // And the other way round
    const std::string copy = saved(own.doc);
    EXPECT_EQ(run("xoj.document.edit('Edit', function() xoj.document.page(1).width = 77 end)"), "");
    EXPECT_EQ(saved(own.doc), copy);
    expectOneStep();
}

TEST_F(DocumentApiTest, handlesOfTwoDocumentsAreNotMixed) {
    OwnDocument own(script->documents, doc.copyForOutput());
    givePage(*script, own.script, "copy");
    ASSERT_EQ(own.script.begin("Import"), EditResult::DONE);
    ASSERT_EQ(run("mine = xoj.document.page(1)"), "");
    for (const auto& [here, there]: {std::pair<std::string, std::string>("mine", "copy"), {"copy", "mine"}}) {
        expectEditError(here + ":elements()[1]:moveTo(" + there + ":layer(2))", "the layer is of another document");
        expectEditError(here + ":elements{ layer = " + there + ":layer(1) }", "the layer is of another document");
        expectEditError(here + ":elements()[1].link = " + there, "\"link\": the page is of another document");
        expectEditError(here + ":layer(1):insert{ kind = 'text', text = 'a', link = " + there + " }",
                        "\"link\": the page is of another document");
    }
    expectError("xoj.document.select(copy:elements())", "the element is of another document");
    expectError("xoj.document.select{ mine:elements()[1], copy:elements()[1] }", "the element is of another document");
    EXPECT_TRUE(window.selection.empty());

    lua_State* L = script->L;
    for (const char* code: {"return copy", "return copy:layer(1)", "return copy:elements()[1]"}) {
        ASSERT_EQ(luaL_dostring(L, code), LUA_OK);
        EXPECT_THROW(xoj::plugin::api::toDocumentTarget(L, -1), xoj::plugin::ScriptError) << code;
        lua_settop(L, 0);
    }
    ASSERT_EQ(luaL_dostring(L, "return mine"), LUA_OK);
    EXPECT_TRUE(xoj::plugin::api::toDocumentTarget(L, -1) == DocumentTarget(doc.getPage(0)->getId()));
    lua_settop(L, 0);

    EXPECT_EQ(own.script.finish(), EditResult::NOTHING);
    expectNothingHappened();
}

TEST_F(DocumentApiTest, aCopyWithoutAnEditIsOnlyRead) {
    OwnDocument own(script->documents, doc.copyForOutput());
    givePage(*script, own.script, "copy");
    EXPECT_EQ(report("report(copy.number, #copy:elements(), copy:elements{ kind = 'text' }[1].text)"),
              Lines{"1 5 some words here"});
    for (const char* code: {"copy.width = 5", "copy.data = 5", "copy:move(2)", "copy:remove()", "copy:insertLayer()",
                            "copy:layer(1).data = 5", "copy:layer(1):move(2)", "copy:layer(1):remove()",
                            "copy:layer(1):insert{ kind = 'text', text = 'a' }", "copy:elements()[1].color = 5",
                            "copy:elements()[1]:move(1, 1)", "copy:elements()[1]:moveTo(copy:layer(2))",
                            "copy:elements()[1]:replaceText('a', 'b')", "copy:elements()[1]:remove()"}) {
        expectError(code, "these pages cannot be changed: an export works on a copy");
        expectEditError(code, "these pages cannot be changed: an export works on a copy");
    }
    EXPECT_EQ(saved(own.doc), before);
    expectNothingHappened();
}

TEST_F(DocumentApiTest, handlesEndWithTheirDocument) {
    std::optional<OwnDocument> own(std::in_place, script->documents, doc.copyForOutput());
    givePage(*script, own->script, "copy");
    ASSERT_EQ(run("layer, e, text = copy:layer(1), copy:elements()[1], tostring(copy) same = copy:layer(1).page"), "");
    own.reset();
    // Another one with the same ids does not take its place
    own.emplace(script->documents, doc.copyForOutput());
    givePage(*script, own->script, "other");
    EXPECT_EQ(
            report("report(copy:exists(), layer:exists(), e:exists(), other:exists(), xoj.document.page(1):exists())"),
            Lines{"false false false true true"});
    EXPECT_EQ(report("report(copy == same, copy == other, copy == xoj.document.page(1), tostring(copy) == text)"),
              Lines{"true false false true"});
    for (const char* code:
         {"return copy.width", "return copy.id", "copy.width = 5", "copy:elements()", "copy:layers()", "copy:move(1)",
          "return layer.number", "layer:elements()", "layer:insert{ kind = 'text', text = 'a' }", "return e.color",
          "e.color = 5", "e:position()", "e:properties()", "e:remove()", "e:moveTo(layer)"}) {
        expectError(code, "this job has ended");
        expectEditError(code, "this job has ended");
    }
    expectEditError("xoj.document.elements()[1].link = copy", "\"link\": the page is of another document");
    expectNothingHappened();
}

// ---- From the review

namespace {
void setGlobal(Script& script, const char* name, const std::string& bytes) {
    lua_pushlstring(script.L, bytes.data(), bytes.size());
    lua_setglobal(script.L, name);
}

/// A PNG of one pixel with a part of this size which no reader needs
std::string pngWithMuchElse(uint32_t size) {
    const auto number = [](uint32_t n) {
        return std::string{static_cast<char>(n >> 24), static_cast<char>(n >> 16), static_cast<char>(n >> 8),
                           static_cast<char>(n)};
    };
    const std::string part = "teSt" + std::string(size, 'x');
    uint32_t check = 0xffffffffU;
    for (const char c: part) {
        check ^= static_cast<unsigned char>(c);
        for (int bit = 0; bit < 8; ++bit) {
            check = (check >> 1) ^ ((check & 1) ? 0xedb88320U : 0U);
        }
    }
    constexpr size_t AFTER_HEADER = 33;
    return pngOf(1, 1).insert(AFTER_HEADER, number(size) + part + number(~check));
}
}  // namespace

TEST_F(DocumentApiTest, aTurnedAndFlippedPictureIsReplacedInItsPlace) {
    setGlobal(*script, "first", pngOf(40, 20));
    setGlobal(*script, "second", pngOf(10, 30));
    ASSERT_EQ(run("xoj.document.edit('Insert', function() e = xoj.document.page(1):layer(1):insert{ kind = 'image', "
                  "image = xoj.image{ bytes = first }, x = 0, y = 0, width = 80, height = 10 } end)"),
              "");
    {
        const DocumentWrite write(doc);
        static_cast<Image&>(*doc.getPage(0)->getLayers()[0]->getElements()[3])
                .setTransformation({0.6, 0.8, 1.6, -1.2, {100, 200}});
    }
    undoRedo.clearContents();
    before = saved(doc);
    const auto expectPlace = [](const Document& where) {
        const auto& image = static_cast<const Image&>(*where.getPage(0)->getLayers()[0]->getElements()[3]);
        const auto size = image.getNaturalSize();
        const auto& m = image.getTransformation();
        EXPECT_NEAR(m.xx * size.width, 24, 1e-4);
        EXPECT_NEAR(m.yx * size.width, 32, 1e-4);
        EXPECT_NEAR(m.xy * size.height, 32, 1e-4);
        EXPECT_NEAR(m.yy * size.height, -24, 1e-4);
        EXPECT_NEAR(m.shift.x, 100, 1e-4);
        EXPECT_NEAR(m.shift.y, 200, 1e-4);
    };
    expectPlace(doc);
    EXPECT_EQ(run("xoj.document.edit('Other', function() e.image = xoj.image{ bytes = second } end)"), "");
    expectPlace(doc);
    expectPlace(*reopened(doc));
    expectOneStep();
}

TEST_F(DocumentApiTest, linksAndWidthsAreTheSameAfterOpeningTheFileAgain) {
    setGlobal(*script, "png", pngOf(4, 2));
    ASSERT_EQ(run(R"(
        local d = xoj.document
        d.edit("Link", function()
            local all = d.page(1):elements()
            all[1].link = d.page(2)
            all[2].link = [[ https://example.org/?a=1&b="<x>' ]]
            all[2].wrap = 40.5
            d.page(1):layer(1):insert{ kind = "image", image = xoj.image{ bytes = png }, x = 0, y = 0, width = 4,
                                       height = 2, link = "https://example.org/picture" }
        end)
    )"),
              "");
    Program again(reopened(doc));
    EXPECT_EQ(again.script.report(R"(
        local all = xoj.document.page(1):layer(1):elements()
        report(all[1].link == xoj.document.page(2), all[2].link == [[ https://example.org/?a=1&b="<x>' ]], all[2].wrap)
        report(all[3].link, all[4].link)
    )"),
              (Lines{"true true 40.5", "false https://example.org/picture"}));
}

TEST_F(DocumentApiTest, anAddressHasNoControlCharacters) {
    for (const char* address: {"a\\tb", "a\\rb", "a\\127b"}) {
        expectEditError("xoj.document.elements()[1].link = '" + std::string(address) + "'",
                        "\"link\": an address is not empty and has no line breaks or control characters");
    }
    expectNothingHappened();
}

TEST_F(DocumentApiTest, anAddressHasALimit) {
    expectEditError("xoj.document.elements()[1].link = ('a'):rep(8001)", "\"link\": an address has at most 8000 bytes");
    expectNothingHappened();
    EXPECT_EQ(report(R"(
        xoj.document.edit("Link", function() xoj.document.elements()[1].link = ('a'):rep(8000) end)
        report(#xoj.document.elements()[1].link)
    )"),
              Lines{"8000"});
}

TEST_F(DocumentApiTest, allSortsOfPicturesCountForTheLimit) {
    setGlobal(*script, "large", pngOf(4000, 3000));
    EXPECT_EQ(report(R"(
        local all = {}
        for i = 1, 8 do all[i] = xoj.image{ bytes = large } end
        local ok, message = pcall(xoj.image, { bytes = large })
        report(ok, message:find("100 megapixels", 1, true) ~= nil)
        all = nil
        report((pcall(xoj.image, { bytes = large })))
    )"),
              (Lines{"false true", "true"}));

    // One pixel and 15 MiB: the memory which it takes is that of the file
    setGlobal(*script, "heavy", pngWithMuchElse(15U << 20));
    EXPECT_EQ(report(R"(
        collectgarbage()
        local all = {}
        for i = 1, 40 do
            local ok, picture = pcall(xoj.image, { bytes = heavy })
            if not ok then report(i, picture:find("100 megapixels", 1, true) ~= nil) break end
            all[i] = picture
        end
    )"),
              Lines{"26 true"});
}

TEST_F(DocumentApiTest, thePictureOfAnElementIsUnpackedOnce) {
    setGlobal(*script, "png", pngOf(40, 20));
    lua_State* L = script->L;
    ASSERT_EQ(luaL_dostring(L, "xoj.document.edit('Insert', function() e = xoj.document.page(1):layer(1):insert{ "
                               "kind = 'image', image = xoj.image{ bytes = png }, x = 0, y = 0, width = 4, height = 2 "
                               "} end) return e.image"),
              LUA_OK)
            << lua_tostring(L, -1);
    auto* picture = xoj::plugin::api::toImage(L, 1);
    ASSERT_TRUE(picture);
    EXPECT_FALSE(picture->decoding) << "nobody has asked for its pixels";
    EXPECT_EQ(xoj::plugin::api::decodingOf(L, *picture), xoj::plugin::api::decodingOf(L, *picture));
    lua_settop(L, 0);
}

#endif
