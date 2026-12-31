/*
 * Xournal++
 *
 * The tools of a plugin (xoj.tools.add): what RegisteredToolGtkTest asks of a tool of C++, errors in each function, the
 * preview, and everything which can end a gesture or take the tool away during one
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <array>
#include <string>
#include <vector>

#include <gdk/gdk.h>  // for GDK_KEY_Escape

#include "../PageViewTestPeer.h"
#include "control/PageBackgroundChangeController.h"
#include "control/ToolHandler.h"
#include "control/pages/PageController.h"
#include "control/settings/ButtonConfig.h"
#include "control/toolstyle/ToolController.h"
#include "gui/inputdevices/InputContext.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/widgets/XournalWidget.h"
#include "model/Element.h"
#include "model/Image.h"
#include "undo/UndoRedoHandler.h"
#include "util/raii/CairoWrappers.h"

#include "LuaApiFixture.h"
#include "WaitFor.h"

#ifdef ENABLE_PLUGINS

namespace {
using xoj::test::waitFor;
using Lines = std::vector<std::string>;

constexpr const char* TOOL = "test.stamp";

/**
 * A tool which draws a red box from the press to the pointer and puts it on the page at the release. `fail` names the
 * function which raises an error, `spin` the one which never returns.
 */
const char* const SCRIPT = R"lua(
fail, spin = nil, nil
function trouble(name)
  if fail == name then error("wrong in " .. name) end
  if spin == name then while true do end end
end
function box(e)
  return {kind = "shape", shape = "rectangle", x = math.min(e.x, e.start.x), y = math.min(e.y, e.start.y),
          width = math.max(math.abs(e.x - e.start.x), 2), height = math.max(math.abs(e.y - e.start.y), 2),
          color = 0xff0000, fill = 0xff0000}
end
tool = xoj.tools.add{
  id = "stamp", label = "Stamp",
  press = function(e, g)
    g.moves = 0
    report("press", e.device)
    trouble("press")
    return {box(e)}
  end,
  move = function(e, g)
    g.moves = g.moves + 1
    report("move", math.floor(e.x), math.floor(e.y))
    trouble("move")
    return {box(e)}
  end,
  release = function(e, g)
    report("release", math.floor(e.x), math.floor(e.y), g.moves)
    trouble("release")
    xoj.document.edit("Stamp", function() e.layer:insert(box(e)) end)
  end,
  cancel = function(g)
    report("cancel", g.moves)
    trouble("cancel")
  end,
}
)lua";

class LuaToolsGtk: public LuaApiTest {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        LuaApiTest::SetUp();
    }
    void TearDown() override {
        if (control) {
            destroyDialogs();
            LuaApiTest::TearDown();
        }
    }

    /// The windows of error reports
    static void destroyDialogs() {
        auto* toplevels = gtk_window_get_toplevels();
        std::vector<GtkWindow*> found;
        for (guint i = 0; i < g_list_model_get_n_items(toplevels); ++i) {
            auto* w = static_cast<GtkWindow*>(g_list_model_get_item(toplevels, i));
            if (ADW_IS_ALERT_DIALOG(w) || ADW_IS_MESSAGE_DIALOG(w) || GTK_IS_MESSAGE_DIALOG(w)) {
                found.push_back(w);
            }
            g_object_unref(w);
        }
        for (auto* w: found) {
            gtk_window_destroy(w);
        }
    }

    TestPlugin& stamp(const std::string& more = "") {
        TestPlugin& p = load(std::string(SCRIPT) + more);
        EXPECT_TRUE(p.valid());
        EXPECT_TRUE(control->getToolController().selectTool(TOOL));
        pump();
        plugin = &p;
        return p;
    }

    std::string inUse() const { return control->getToolHandler()->activeCanvasTool().id(); }

    bool said(const std::string& start) const {
        const Lines lines = plugin->output();
        return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) { return l.starts_with(start); });
    }
    /// The first words of the reported lines
    Lines calls() const {
        Lines words;
        for (const std::string& line: plugin->output()) {
            words.push_back(line.substr(0, line.find(' ')));
        }
        return words;
    }

    /// `move` runs with the next frame
    void move(double x, double y) {
        const std::string line =
                "move " + std::to_string(static_cast<int>(x)) + " " + std::to_string(static_cast<int>(y));
        const auto count = [&] {
            const Lines lines = plugin->output();
            return std::count_if(lines.begin(), lines.end(), [&](const std::string& l) { return l.starts_with(line); });
        };
        const auto before = count();
        view->onMotionNotifyEvent(pos(x, y));
        ASSERT_TRUE(waitFor([&] { return count() > before; }, 10)) << line;
    }
    /// `release` and `cancel` run from the main loop
    void release(double x, double y) {
        view->onButtonReleaseEvent(pos(x, y));
        pump();
    }
    void press(double x = 100, double y = 100) { view->onButtonPressEvent(pos(x, y)); }

    bool isRedAt(int x, int y) {
        xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 400, 400),
                                            xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
        GdkRectangle area{0, 0, 400, 400};
        view->paintPage(cr.get(), &area);
        cairo_surface_flush(surface.get());
        const auto* row =
                cairo_image_surface_get_data(surface.get()) + y * cairo_image_surface_get_stride(surface.get());
        return reinterpret_cast<const uint32_t*>(row)[x] == 0xffff0000U;
    }

    void waitForPage() {
        view->rerenderPage();
        ASSERT_TRUE(waitFor([this] { return PageViewTestPeer::isRendered(view); }, 10));
    }

    /// Nothing of the tool is left, neither on the page nor in the undo list
    void expectNothing(size_t before) {
        EXPECT_FALSE(isRedAt(150, 130)) << "the preview is gone";
        EXPECT_EQ(elementCount(), before);
        EXPECT_FALSE(canUndo());
    }

    TestPlugin* plugin = nullptr;
};

TEST_F(LuaToolsGtk, itIsSelectedByIdAndItsHandleRemovesIt) {
    stamp(R"lua(
function twice()
  local ok, message = pcall(xoj.tools.add, {id = "stamp", label = "Again", press = function() end})
  report(ok, (message:gsub("^.-: ", "")))
end
function drop() tool:remove() tool:remove() report(pcall(tool.select, tool)) end
function pick() tool:select() report(tool.id, app.getToolInfo("active").type) end
)lua");
    EXPECT_EQ(inUse(), TOOL);
    ASSERT_TRUE(control->getToolController().selectTool("xournalpp.pen"));
    EXPECT_TRUE(plugin->call("pick"));
    EXPECT_EQ(inUse(), TOOL);
    EXPECT_EQ(plugin->output().back(), "test.stamp none");

    EXPECT_TRUE(plugin->call("twice"));
    EXPECT_NE(plugin->output().back().find("there is a tool with this id already"), std::string::npos);

    EXPECT_TRUE(plugin->call("drop"));
    pump();
    EXPECT_NE(inUse(), TOOL);
    EXPECT_FALSE(control->getToolController().selectTool(TOOL));
    EXPECT_EQ(plugin->output().back().substr(0, 5), "false");
}

TEST_F(LuaToolsGtk, pressMoveAndReleaseDrawAPreviewAndMakeOneUndoStep) {
    stamp();
    waitForPage();
    const size_t before = elementCount();

    press();
    move(200, 160);
    EXPECT_TRUE(isRedAt(150, 130));
    EXPECT_EQ(elementCount(), before) << "a preview is not in the page";
    move(130, 120);
    EXPECT_FALSE(isRedAt(150, 130)) << "replaced by a smaller one";
    EXPECT_TRUE(isRedAt(115, 110));
    release(200, 160);

    EXPECT_EQ(plugin->output(), (Lines{"press mouse", "move 200 160", "move 130 120", "release 200 160 2"}));
    EXPECT_EQ(elementCount(), before + 1);
    EXPECT_TRUE(waitFor([this] { return isRedAt(150, 130); }, 10)) << "the rectangle is on the page now";
    undo();
    EXPECT_EQ(elementCount(), before);
    EXPECT_FALSE(canUndo());
}

/// However many events come before a frame, `move` gets the last one once
TEST_F(LuaToolsGtk, manyMotionsAreOneCallOfMove) {
    stamp();
    press();
    for (int i = 1; i <= 40; ++i) {
        view->onMotionNotifyEvent(pos(100 + i, 100 + i));
    }
    ASSERT_TRUE(waitFor([&] { return said("move"); }, 10));
    release(150, 150);
    EXPECT_EQ(plugin->output(), (Lines{"press mouse", "move 140 140", "release 150 150 1"}));
}

TEST_F(LuaToolsGtk, aCancelledSequenceLeavesNothing) {
    stamp();
    waitForPage();
    const size_t before = elementCount();
    press();
    move(200, 160);
    view->onSequenceCancelEvent(device);
    EXPECT_FALSE(isRedAt(150, 130)) << "at once, before cancel has run";
    pump();
    EXPECT_EQ(calls(), (Lines{"press", "move", "cancel"}));
    expectNothing(before);
}

TEST_F(LuaToolsGtk, escapeAnotherToolAndUndo) {
    stamp();
    waitForPage();
    const size_t before = elementCount();

    press();
    move(200, 160);
    view->onKeyPressEvent(KeyEvent{.keyval = GDK_KEY_Escape});
    pump();
    EXPECT_EQ(calls(), (Lines{"press", "move", "cancel"}));
    expectNothing(before);
    view->onButtonReleaseEvent(pos(200, 160));

    press();
    ASSERT_TRUE(control->getToolController().selectTool("xournalpp.pen"));
    pump();
    EXPECT_EQ(calls(), (Lines{"press", "move", "cancel", "press", "cancel"}));
    expectNothing(before);
}

TEST_F(LuaToolsGtk, anErrorOrAnEndlessLoopInEachFunction) {
    stamp("function set(a, b) fail, spin = a, b end\n"
          "function failPress() set('press') end\nfunction spinPress() set(nil, 'press') end\n"
          "function failMove() set('move') end\nfunction spinMove() set(nil, 'move') end\n"
          "function failRelease() set('release') end\nfunction spinRelease() set(nil, 'release') end\n"
          "function failCancel() set('cancel') end\nfunction spinCancel() set(nil, 'cancel') end\n"
          "function fine() set() end\n");
    waitForPage();
    const size_t before = elementCount();

    for (const char* what: {"failPress", "spinPress"}) {
        SCOPED_TRACE(what);
        ASSERT_TRUE(plugin->call(what));
        press();
        view->onMotionNotifyEvent(pos(200, 160));
        release(200, 160);
        EXPECT_FALSE(said("release"));
        expectNothing(before);
        destroyDialogs();
    }
    for (const char* what: {"failMove", "spinMove"}) {
        SCOPED_TRACE(what);
        ASSERT_TRUE(plugin->call(what));
        press();
        move(200, 160);
        release(200, 160);
        EXPECT_FALSE(said("release"));
        expectNothing(before);
        destroyDialogs();
    }
    for (const char* what: {"failRelease", "spinRelease"}) {
        SCOPED_TRACE(what);
        ASSERT_TRUE(plugin->call(what));
        press();
        move(200, 160);
        release(200, 160);
        EXPECT_TRUE(said("release"));
        expectNothing(before);
        destroyDialogs();
    }
    for (const char* what: {"failCancel", "spinCancel"}) {
        SCOPED_TRACE(what);
        ASSERT_TRUE(plugin->call(what));
        press();
        view->onSequenceCancelEvent(device);
        pump();
        expectNothing(before);
        destroyDialogs();
    }
    // And it still works
    ASSERT_TRUE(plugin->call("fine"));
    press();
    move(160, 140);
    release(200, 160);
    EXPECT_EQ(elementCount(), before + 1);
}

/// What press and move cannot do, and what a list of items with a mistake says
TEST_F(LuaToolsGtk, theyOnlyReadAndDraw) {
    TestPlugin& p = load(R"lua(
function try(name, fn)
  local ok, message = pcall(fn)
  report(name, ok, ok and "" or (message:gsub("^.-:%d+: ", "")))
end
xoj.tools.add{id = "stamp", label = "Stamp",
  press = function(e)
    try("edit", function() xoj.document.edit("Nothing", function() end) end)
    try("dialog", function() app.openDialog("?", {"OK"}) end)
    try("page", function() app.setCurrentPage(1) end)
    try("insert", function() e.layer:insert({kind = "text", text = "a", x = 1, y = 1}) end)
  end}
)lua");
    plugin = &p;
    ASSERT_TRUE(control->getToolController().selectTool(TOOL));
    press();
    release(100, 100);
    const Lines lines = p.output();
    ASSERT_EQ(lines.size(), 4U);
    for (const std::string& line: lines) {
        EXPECT_NE(line.find(" false "), std::string::npos) << line;
    }
    EXPECT_NE(lines[0].find("changed in release"), std::string::npos) << lines[0];
    EXPECT_FALSE(canUndo());
}

TEST_F(LuaToolsGtk, textSizeAndItsMistakes) {
    TestPlugin& p = load(R"lua(
local font = {name = "Sans", size = 10}
local w, h = xoj.textSize("word word", font)
local nw, nh = xoj.textSize("word word", font, w / 2 + 2)
report(w > 2 * h, nw < w, nh > h)
-- Without a font, or a part of it: that of a new text element, as for a text item
local usual = app.getFont()
report(xoj.textSize("a") == xoj.textSize("a", usual),
       xoj.textSize("a", {size = 30}) == xoj.textSize("a", {name = usual.name, size = 30}))
for _, args in ipairs{ {5, font}, {"a", false}, {"a", {name = 5, size = {}}}, {"a", {name = "Sans", size = 0/0}},
                       {"a", {name = "Sans", size = 1e9}}, {"a", font, -1}, {"a", font, 0/0}, {"a", font, 1e9},
                       {("a"):rep(10001), font}, {"\255", font} } do
  local ok, message = pcall(xoj.textSize, table.unpack(args, 1, 3))
  report(ok, (message:gsub("^.-:%d+: ", "")))
end
)lua");
    const Lines lines = p.output();
    ASSERT_EQ(lines.size(), 12U) << p.loadProblem();
    EXPECT_EQ(lines[0], "true true true");
    EXPECT_EQ(lines[1], "true true");
    for (size_t i = 2; i < lines.size(); ++i) {
        EXPECT_TRUE(lines[i].starts_with("false ")) << lines[i];
    }
    EXPECT_NE(lines[2].find("text: must be a text"), std::string::npos) << lines[2];
    EXPECT_NE(lines[3].find("font: must be a font such as"), std::string::npos) << lines[3];
    EXPECT_NE(lines[7].find("width"), std::string::npos) << lines[7];
}

TEST_F(LuaToolsGtk, everyBadItemIsNamed) {
    TestPlugin& p = load(R"lua(
items = {
  {{{}}, "item 1: an item needs a \"kind\""},
  {{5}, "item 1: an item is a table"},
  {{{kind = "circle"}}, "item 1 (circle): "},
  {{{kind = "path"}}, "item 1 (path): a path needs \"points\" or \"steps\""},
  {{{kind = "shape", shape = "rectangle", x = 2e5, y = 0, width = 1, height = 1}}, "item 1 (shape): "},
  {{{kind = "path", points = {{x = 1}}}}, "item 1 (path): point 1 needs x and y"},
  {{{kind = "path", points = {{x = 1, y = 0/0}}}}, "item 1 (path): point 1"},
  {{{kind = "path", steps = {{"jump", 1, 2}}}}, "item 1 (path): step 1: a step is"},
  {{{kind = "path", steps = {{"line", 1}}}}, "item 1 (path): step 1: \"line\" takes 2 numbers"},
  {{{kind = "path", points = {}, size = 2}}, "item 1 (path): a path has no \"size\""},
  {{{kind = "path", points = {}, opacity = 2}}, "item 1 (path): \"opacity\""},
  {{{kind = "shape", shape = "arrow", points = {{x = 1, y = 1}, {x = 9, y = 9}}}}, "the preview draws the shapes"},
  {{{kind = "shape", shape = "rectangle", x = 1, y = 1}}, "item 1 (shape): "},
  {{{kind = "text", text = "a", x = 1, y = 1, bold = true}}, "the preview of a text cannot draw \"bold\""},
  {{{kind = "image", x = 1, y = 1, width = 9, height = 9}}, "item 1 (image): "},
  {{kind = "path", points = {}}, "put an item into braces"},
  {5, "a list of items, nil or false"},
}
at = 0
xoj.tools.add{id = "stamp", label = "Stamp", press = function() at = at + 1 return items[at][1] end}
function expected()
  local ok, message = pcall(function() end)
  report(items[at][2])
end
)lua");
    plugin = &p;
    ASSERT_TRUE(control->getToolController().selectTool(TOOL));
    std::vector<std::string> messages;
    const auto handler = g_log_set_handler(
            "xopp", static_cast<GLogLevelFlags>(G_LOG_LEVEL_MASK),
            [](const gchar*, GLogLevelFlags, const gchar* message, gpointer data) {
                static_cast<std::vector<std::string>*>(data)->emplace_back(message);
            },
            &messages);
    for (int i = 0; i < 17; ++i) {
        SCOPED_TRACE("list " + std::to_string(i + 1));
        messages.clear();
        press();
        release(100, 100);
        ASSERT_TRUE(p.call("expected"));
        const std::string wanted = p.output().back();
        EXPECT_TRUE(std::any_of(messages.begin(), messages.end(),
                                [&](const std::string& m) { return m.find(wanted) != std::string::npos; }))
                << wanted << " in " << (messages.empty() ? "(nothing)" : messages.back());
        destroyDialogs();
    }
    g_log_remove_handler("xopp", handler);
    EXPECT_FALSE(canUndo());
}

TEST_F(LuaToolsGtk, theToolIsRemovedInsideOfItsOwnMove) {
    stamp("function arm() trouble = function(name) if name == 'move' then tool:remove() end end end\n");
    waitForPage();
    const size_t before = elementCount();
    ASSERT_TRUE(plugin->call("arm"));
    press();
    move(200, 160);
    pump();
    view->onMotionNotifyEvent(pos(220, 180));
    release(220, 180);
    EXPECT_EQ(calls(), (Lines{"press", "move"})) << "nothing of it runs any more";
    EXPECT_NE(inUse(), TOOL);
    expectNothing(before);
}

TEST_F(LuaToolsGtk, releaseOpensADialogAndRemovesItsTool) {
    stamp(R"lua(
function answered() report("answered") end
function arm()
  trouble = function(name)
    if name == "release" then
      app.openDialog("A question", {"Yes"}, "answered")
      tool:remove()
    end
  end
end
)lua");
    waitForPage();
    const size_t before = elementCount();
    ASSERT_TRUE(plugin->call("arm"));
    press();
    move(200, 160);
    release(200, 160);
    ASSERT_TRUE(waitFor([&] { return inUse() != TOOL; }, 10));
    EXPECT_EQ(calls(), (Lines{"press", "move", "release"}));
    EXPECT_EQ(elementCount(), before + 1) << "the edit after the dialog was opened";
    EXPECT_FALSE(control->getToolController().selectTool(TOOL));
}

TEST_F(LuaToolsGtk, releaseAddsItsToolAnewWithTheSameId) {
    stamp(R"lua(
function arm()
  trouble = function(name)
    if name ~= "release" then return end
    local function add(label)
      return xoj.tools.add{id = "stamp", label = label, press = function() report("new-press") return {} end}
    end
    tool:remove()
    local gone = add("Gone at once")
    gone:remove()
    tool = add("Anew")
    report("twice", pcall(add, "Twice"))
    tool:select()
  end
end
)lua");
    waitForPage();
    ASSERT_TRUE(plugin->call("arm"));
    press();
    release(100, 100);
    const auto label = [&] { return std::string(control->getToolHandler()->activeCanvasTool().spec().displayName); };
    ASSERT_TRUE(waitFor([&] { return label() == "Anew"; }, 10)) << label() << "\n" << plugin->output().back();
    EXPECT_TRUE(said("twice false")) << "one tool of this id at a time";
    press();
    release(100, 100);
    EXPECT_EQ(plugin->output().back(), "new-press");
}

TEST_F(LuaToolsGtk, thePluginGoesDuringAGesture) {
    stamp();
    waitForPage();
    const size_t before = elementCount();
    press();
    move(200, 160);
    plugins.clear();
    plugin = nullptr;
    pump();
    EXPECT_NE(inUse(), TOOL);
    view->onMotionNotifyEvent(pos(220, 180));
    release(220, 180);
    expectNothing(before);
}

TEST_F(LuaToolsGtk, thePluginGoesBeforeTheReleaseHasRun) {
    stamp();
    waitForPage();
    const size_t before = elementCount();
    press();
    view->onButtonReleaseEvent(pos(200, 160));
    plugins.clear();
    plugin = nullptr;
    pump();
    expectNothing(before);
}

TEST_F(LuaToolsGtk, thePageIsRemovedDuringAGestureOrBeforeTheRelease) {
    stamp();
    control->getPageBackgroundChangeController()->insertNewPage(1, false);
    control->getUndoRedoHandler()->clearContents();
    pump();
    for (const bool beforeRelease: {false, true}) {
        SCOPED_TRACE(beforeRelease ? "between release and its call" : "during the gesture");
        view = xournal->getViewFor(1);
        ASSERT_NE(view, nullptr);
        press();
        if (beforeRelease) {
            view->onButtonReleaseEvent(pos(200, 160));
        }
        control->getPageController().deletePages({1});
        pump();
        EXPECT_FALSE(said("release"));
        EXPECT_EQ(calls().back(), "cancel");
        undo();
    }
    view = xournal->getViewFor(0);
}

TEST_F(LuaToolsGtk, anotherDocumentIsOpenedBeforeTheReleaseHasRun) {
    stamp();
    press();
    view->onButtonReleaseEvent(pos(200, 160));
    control->getDocumentOpener().newFile();
    pump();
    view = xournal->getViewFor(0);
    page = control->getDocument()->getPage(0);
    EXPECT_FALSE(said("release"));
    EXPECT_FALSE(canUndo());
}

TEST_F(LuaToolsGtk, undoDuringAGestureLeavesItRunning) {
    stamp();
    const size_t before = elementCount();
    press();
    release(120, 120);
    press(150, 150);
    undo();
    EXPECT_EQ(elementCount(), before);
    release(200, 200);
    EXPECT_EQ(elementCount(), before + 1);
    EXPECT_EQ(calls(), (Lines{"press", "release", "press", "release"}));
}

/// One table for both: what the preview shows is what layer:insert() puts there
TEST_F(LuaToolsGtk, theSameTableIsPreviewAndElement) {
    TestPlugin& p = load(R"lua(
local picture
local function things()
  picture = picture or xoj.image("square.png")
  return {
    {kind = "shape", shape = "rectangle", x = 40, y = 40, width = 80, height = 50, color = 0x000000, lineWidth = 4},
    {kind = "shape", shape = "ellipse", x = 150, y = 40, width = 80, height = 50, fill = 0x000000},
    {kind = "text", text = "Hg 123\nsecond", x = 40, y = 150, font = {name = "Sans", size = 20}},
    {kind = "image", image = picture, x = 150, y = 150, width = 60, height = 30},
  }
end
at = 0
function nextThing() at = at + 1 end
xoj.tools.add{id = "stamp", label = "Stamp", press = function() return {things()[at]} end,
  release = function(e)
    xoj.document.edit("Stamp", function() e.layer:insert(things()[at]) end)
  end}
)lua");
    plugin = &p;
    {
        cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 60, 30);
        cairo_t* cr = cairo_create(surface);
        cairo_paint(cr);
        cairo_destroy(cr);
        ASSERT_EQ(cairo_surface_write_to_png(surface, (p.dir / "square.png").string().c_str()), CAIRO_STATUS_SUCCESS);
        cairo_surface_destroy(surface);
    }
    ASSERT_TRUE(control->getToolController().selectTool(TOOL));
    pump();
    waitForPage();

    /// The pixels of the page view which are not as on the empty page
    const auto painted = [this] {
        xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 400, 400),
                                            xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
        GdkRectangle area{0, 0, 400, 400};
        view->paintPage(cr.get(), &area);
        cairo_surface_flush(surface.get());
        const auto* data = cairo_image_surface_get_data(surface.get());
        const int stride = cairo_image_surface_get_stride(surface.get());
        std::vector<uint32_t> pixels;
        for (int y = 0; y < 400; ++y) {
            const auto* row = reinterpret_cast<const uint32_t*>(data + y * stride);
            pixels.insert(pixels.end(), row, row + 400);
        }
        return pixels;
    };
    for (const char* what: {"rectangle", "ellipse", "text", "image"}) {
        SCOPED_TRACE(what);
        ASSERT_TRUE(p.call("nextThing"));
        const auto empty = painted();
        /// The box around what differs from the empty page: left, top, right, bottom
        const auto extent = [&] {
            const auto pixels = painted();
            std::array<int, 4> box{400, 400, -1, -1};
            for (int i = 0; i < 400 * 400; ++i) {
                if (pixels[i] != empty[i]) {
                    box = {std::min(box[0], i % 400), std::min(box[1], i / 400), std::max(box[2], i % 400),
                           std::max(box[3], i / 400)};
                }
            }
            return box;
        };
        press();
        const auto preview = extent();
        ASSERT_GE(preview[2], preview[0]) << "nothing is shown";
        release(100, 100);
        ASSERT_TRUE(waitFor([&] { return extent()[2] >= 0; }, 10));
        const auto element = extent();
        for (size_t i = 0; i < 4; ++i) {
            // A preview lays text out without hinted metrics, to look the same at every zoom; the page hints them
            const int tolerance = std::string_view(what) == "text" ? 2 : 1;
            EXPECT_NEAR(preview[i], element[i], tolerance) << "side " << i;
        }
        undo();
        ASSERT_TRUE(waitFor([&] { return extent()[2] < 0; }, 10));
    }
}

/// As the canvas gets the events of a device
class LuaToolInput: public LuaToolsGtk {
protected:
    bool send(InputDeviceClass cls, InputEventType type, double x, double y, guint button = 1,
              GdkEventSequence* sequence = nullptr, GdkModifierType state = GdkModifierType(0)) {
        auto* input = GTK_XOURNAL(xournal->getWidget())->input;
        auto* seat = gdk_display_get_default_seat(gtk_widget_get_display(xournal->getWidget()));
        const auto origin = view->getPixelPosition();
        InputEvent e{};
        e.type = type;
        e.device = cls == INPUT_DEVICE_TOUCHSCREEN ? gdk_seat_get_keyboard(seat) : gdk_seat_get_pointer(seat);
        e.deviceId = DeviceId(e.device);
        e.timestamp = time += 50;
        e.relative = {origin.x + x, origin.y + y};
        e.absolute = e.relative;
        e.button = button;
        e.pressure = Point::NO_PRESSURE;
        e.state = state;
        e.deviceName = cls == INPUT_DEVICE_TOUCHSCREEN ? "test touch" : "test device";
        e.deviceClass = cls;
        e.sequence = sequence;
        const bool handled =
                cls == INPUT_DEVICE_MOUSE ? input->dispatchMouseEventForTest(e) : input->dispatchStylusEventForTest(e);
        pump();
        return handled;
    }

    guint32 time = 1000;
};

/// The gestures, and what the functions of the tool hear of each
TEST_F(LuaToolInput, theGestureTable) {
    stamp();
    struct Row {
        const char* name;
        InputDeviceClass device;
        GdkModifierType state;
        const char* heard;
    };
    const Row rows[] = {{"mouse", INPUT_DEVICE_MOUSE, GdkModifierType(0), "press mouse"},
                        {"pen", INPUT_DEVICE_PEN, GdkModifierType(0), "press pen"},
                        {"eraser end of the pen", INPUT_DEVICE_ERASER, GdkModifierType(0), ""},
                        {"with Shift", INPUT_DEVICE_MOUSE, GDK_SHIFT_MASK, "press mouse"},
                        {"with Ctrl", INPUT_DEVICE_MOUSE, GDK_CONTROL_MASK, "press mouse"}};
    for (const Row& row: rows) {
        SCOPED_TRACE(row.name);
        const size_t lines = plugin->output().size();
        const size_t before = elementCount();
        send(row.device, BUTTON_PRESS_EVENT, 100, 100, 1, nullptr, row.state);
        send(row.device, BUTTON_RELEASE_EVENT, 100, 100, 1, nullptr, row.state);
        if (*row.heard) {
            const Lines output = plugin->output();
            ASSERT_EQ(output.size(), lines + 2);
            EXPECT_EQ(output[lines], row.heard);
            EXPECT_EQ(output[lines + 1].substr(0, 7), "release");
            EXPECT_EQ(elementCount(), before + 1);
        } else {
            EXPECT_EQ(plugin->output().size(), lines) << "the tool of the eraser gets it";
        }
    }
}

TEST_F(LuaToolInput, itWorksOnAStylusButton) {
    stamp();
    ASSERT_TRUE(control->getToolController().selectTool("xournalpp.pen"));
    auto* config = control->getSettings()->getButtonConfig(BUTTON_STYLUS_ONE);
    config->setTool(TOOL, "Stamp");
    control->getToolHandler()->loadButtonSettings();
    const size_t before = elementCount();

    send(INPUT_DEVICE_PEN, BUTTON_PRESS_EVENT, 100, 100, 2);
    send(INPUT_DEVICE_PEN, BUTTON_PRESS_EVENT, 100, 100, 1);
    EXPECT_EQ(inUse(), TOOL);
    send(INPUT_DEVICE_PEN, BUTTON_RELEASE_EVENT, 160, 140, 1);
    send(INPUT_DEVICE_PEN, BUTTON_RELEASE_EVENT, 160, 140, 2);

    EXPECT_EQ(calls(), (Lines{"press", "release"}));
    EXPECT_EQ(elementCount(), before + 1);
    EXPECT_EQ(inUse(), "xournalpp.pen");
}

TEST_F(LuaToolInput, aSecondFingerEndsTheGesture) {
    stamp();
    control->getSettings()->setTouchDrawingEnabled(true);
    const size_t before = elementCount();
    auto* first = reinterpret_cast<GdkEventSequence*>(0x10);
    auto* second = reinterpret_cast<GdkEventSequence*>(0x20);
    send(INPUT_DEVICE_TOUCHSCREEN, BUTTON_PRESS_EVENT, 100, 100, 1, first);
    send(INPUT_DEVICE_TOUCHSCREEN, BUTTON_PRESS_EVENT, 300, 300, 1, second);
    send(INPUT_DEVICE_TOUCHSCREEN, BUTTON_RELEASE_EVENT, 300, 300, 1, second);
    send(INPUT_DEVICE_TOUCHSCREEN, BUTTON_RELEASE_EVENT, 100, 100, 1, first);
    EXPECT_EQ(calls(), (Lines{"press", "cancel"}));
    EXPECT_EQ(elementCount(), before);
}

}  // namespace

#endif
