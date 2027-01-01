/*
 * Xournal++
 *
 * The block "drawing": when it is drawn, what it shows, what its function may do, and that nothing outlives what it
 * belongs to
 *
 * @license GNU GPLv2 or later
 */

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <adwaita.h>
#include <gtest/gtest.h>

#include "control/settings/Settings.h"
#include "gui/blocks/AreaPaint.h"
#include "gui/blocks/DrawingArea.h"
#include "gui/sidebar/BuiltInTabs.h"
#include "plugin/Plugin.h"

#include "PanelDriver.h"

#ifdef ENABLE_PLUGINS

namespace area = xoj::blocks::test;

namespace {

/// Holds the painting thread until it is released, so that a test can do something while a painting runs
struct Gate {
    std::mutex mutex;
    std::condition_variable changed;
    bool open = false;
    std::atomic<int> arrived{0};

    void wait() {
        ++arrived;
        std::unique_lock lock(mutex);
        changed.wait(lock, [this]() { return open; });
    }
    void release() {
        {
            std::lock_guard lock(mutex);
            open = true;
        }
        changed.notify_all();
    }
};

class PluginDrawing: public PanelTest {
protected:
    void SetUp() override { area::setPaintBudget(std::chrono::seconds(5)); }
    void TearDown() override {
        if (gate) {
            gate->release();
        }
        PanelTest::TearDown();
        xoj::test::waitFor([]() { return xoj::blocks::countPaintingsBeside() == 0; }, 10);
        area::setBeforePainting({});
        area::setPaintBudget(xoj::blocks::PAINT_BUDGET);
        area::setAreaScale(0);
        area::setKeepUnseen(std::chrono::seconds(10));
        area::setMaxTextureBytes(xoj::blocks::MAX_TEXTURE_BYTES);
        area::setNoThreads(false);
        area::setHighContrast(false);
        area::setWindowState(0);
        gtk_settings_reset_property(gtk_settings_get_default(), "gtk-overlay-scrolling");
        adw_style_manager_set_color_scheme(adw_style_manager_get_default(), ADW_COLOR_SCHEME_DEFAULT);
        runMainLoop(20);
    }
    static void runMainLoop(int ms) { xoj::test::runMainLoop(ms); }
    /// As the preference of the app does it: the window keeps to it
    void theme(bool dark) const {
        control->getSettings()->setThemeVariant(dark ? THEME_VARIANT_FORCE_DARK : THEME_VARIANT_FORCE_LIGHT);
        control->getWindow()->updateColorscheme();
    }

    /// A plugin whose panel "p" holds the blocks. `draw` counts its calls in DRAWN
    void startDrawing(const std::string& content, const std::string& more = "", const std::string& ini = "") {
        startWith("local panel = xoj.panels.add{id = 'p', label = 'P', icon = 'view-list-symbolic'}\n"
                  "DRAWN = 0\n"
                  "local function red(a)\n"
                  "  DRAWN = DRAWN + 1\n"
                  "  report('draw ' .. DRAWN .. ' ' .. a.width .. 'x' .. a.height)\n"
                  "  return { { kind = 'path', points = { 0, 0, a.width, 0, a.width, a.height, 0, a.height },\n"
                  "             fill = 0xff0000 } }, 'a red box'\n"
                  "end\n" +
                          more + "\npanel:setContent{ " + content + " }\n",
                  ini);
    }

    GtkWidget* drawing(int n = 0) const {
        std::vector<GtkWidget*> all;
        findWidget(GTK_WIDGET(gtkWindow()), [&](GtkWidget* w) {
            if (std::string(G_OBJECT_TYPE_NAME(w)) == "XojDrawingArea") {
                all.push_back(w);
            }
            return false;
        });
        return n < static_cast<int>(all.size()) ? all[static_cast<size_t>(n)] : nullptr;
    }
    /// The pixel of the texture, 0xAARRGGBB; 0 also if there is none
    uint32_t pixel(int x, int y, int n = 0) const {
        GdkTexture* texture = drawing(n) ? area::areaTexture(drawing(n)) : nullptr;
        if (!texture) {
            return 0;
        }
        const int width = gdk_texture_get_width(texture);
        const int height = gdk_texture_get_height(texture);
        std::vector<uint32_t> data(static_cast<size_t>(width) * static_cast<size_t>(height));
        gdk_texture_download(texture, reinterpret_cast<guchar*>(data.data()), static_cast<gsize>(width) * 4);
        return x < width && y < height ? data[static_cast<size_t>(y) * width + static_cast<size_t>(x)] : 0;
    }
    bool shows(uint32_t color, int n = 0) const {
        return xoj::test::waitFor([&]() { return pixel(5, 5, n) == color; }, 5);
    }
    std::string error(int n = 0) const { return drawing(n) ? area::areaError(drawing(n)) : "(no area)"; }
    size_t calls() const {
        size_t n = 0;
        for (const auto& line: output()) {
            n += line.starts_with("draw ");
        }
        return n;
    }
    void pause() {
        runMainLoop(200);
        settle();
    }
    /// Holds each painting beside the main thread, and makes every one go there
    void holdPaintings() {
        gate = std::make_shared<Gate>();
        area::setBeforePainting([g = gate]() { g->wait(); });
    }

    std::shared_ptr<Gate> gate;

    /// How many nodes of the kind the area puts on the screen
    int nodes(GskRenderNodeType kind) const { return static_cast<int>(renderNodes(kind).size()); }
    std::set<std::string> textColors() const {
        std::set<std::string> colors;
        for (const std::string& color: renderNodes(GSK_TEXT_NODE)) {
            colors.insert(color);
        }
        return colors;
    }
    /// One entry for each node of the kind: its color if it is a text
    std::vector<std::string> renderNodes(GskRenderNodeType kind) const {
        std::vector<std::string> found;
        GtkSnapshot* snapshot = gtk_snapshot_new();
        GtkWidget* w = drawing();
        GTK_WIDGET_GET_CLASS(w)->snapshot(w, snapshot);
        GskRenderNode* root = gtk_snapshot_free_to_node(snapshot);
        if (root) {
            walk(root, kind, found);
            gsk_render_node_unref(root);
        }
        return found;
    }
    static void walk(GskRenderNode* node, GskRenderNodeType kind, std::vector<std::string>& found) {
        if (gsk_render_node_get_node_type(node) == kind) {
            std::string color;
            if (kind == GSK_TEXT_NODE) {
                G_GNUC_BEGIN_IGNORE_DEPRECATIONS
                char* name = gdk_rgba_to_string(gsk_text_node_get_color(node));
                G_GNUC_END_IGNORE_DEPRECATIONS
                color = name;
                g_free(name);
            }
            found.push_back(color);
        }
        switch (gsk_render_node_get_node_type(node)) {
            case GSK_CONTAINER_NODE:
                for (guint i = 0; i < gsk_container_node_get_n_children(node); ++i) {
                    walk(gsk_container_node_get_child(node, i), kind, found);
                }
                break;
            case GSK_TRANSFORM_NODE:
                walk(gsk_transform_node_get_child(node), kind, found);
                break;
            case GSK_CLIP_NODE:
                walk(gsk_clip_node_get_child(node), kind, found);
                break;
            default:
                break;
        }
    }
    gint64 frame() const {
        return gdk_frame_clock_get_frame_counter(gtk_widget_get_frame_clock(GTK_WIDGET(gtkWindow())));
    }
    /// Waits until the window has made no frame for a while: animations of it are over then
    bool quiet() const {
        for (int i = 0; i < 20; ++i) {
            const gint64 from = frame();
            xoj::test::runMainLoop(400);
            if (frame() == from) {
                return true;
            }
        }
        return false;
    }
};

/// Takes away the window of its own area while it draws
struct Destroying: xoj::blocks::AreaPainter {
    mutable GtkWindow* window = nullptr;
    std::optional<xoj::blocks::AreaDrawn> draw(const xoj::blocks::AreaLook&) const override {
        gtk_window_destroy(std::exchange(window, nullptr));
        return xoj::blocks::AreaDrawn{};
    }
    std::shared_ptr<std::atomic<size_t>> textureBytes() const override {
        return std::make_shared<std::atomic<size_t>>(0);
    }
    void note(const std::string&) const override {}
};

TEST_F(PluginDrawing, anAreaMayGoWhileItIsDrawn) {
    startDrawing("{kind = 'label', text = 'x'}");
    auto painter = std::make_shared<Destroying>();
    auto state = std::make_shared<xoj::blocks::AreaState>();
    state->painter = painter;
    GtkWidget* window = gtk_window_new();
    painter->window = GTK_WINDOW(window);
    GtkWidget* made = xoj::blocks::newDrawingArea(state);
    xoj::blocks::updateDrawingArea(made, "x", {100, std::nullopt});
    gtk_window_set_child(GTK_WINDOW(window), made);
    const size_t before = area::countAreas();
    gtk_window_present(GTK_WINDOW(window));
    EXPECT_TRUE(xoj::test::waitFor([&]() { return area::countAreas() == before - 1; }, 5));
    runMainLoop(100);
}

/// A drawing which is not cheap, so that it is painted beside the main thread
const char* const GRADIENT = R"LUA(
local function slow(a)
  report('draw slow')
  return { { kind = 'path', points = { 0, 0, a.width, 0, a.width, a.height },
             fill = { from = {x = 0, y = 0}, to = {x = 1, y = 1}, stops = { {color = 0xff0000}, {color = 0xff0000} } } } },
         'a slow triangle'
end
)LUA";

TEST_F(PluginDrawing, drawsOnceAndShowsIt) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = red}");
    ASSERT_TRUE(drawing());
    EXPECT_TRUE(shows(0xffff0000));
    pause();
    EXPECT_EQ(calls(), 1U);
    GdkTexture* texture = area::areaTexture(drawing());
    EXPECT_EQ(gdk_texture_get_height(texture), 100 * gtk_widget_get_scale_factor(drawing()));
    EXPECT_EQ(error(), "");
}

TEST_F(PluginDrawing, manyRedrawsBeforeAFrameAreOneDrawing) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = red}",
                 "xoj.commands.add{id = 'again', label = 'Again', run = function()\n"
                 "  for _ = 1, 10 do panel:redraw('g') end end}");
    ASSERT_TRUE(shows(0xffff0000));
    pause();
    run("again");
    pause();
    EXPECT_EQ(calls(), 2U);
}

TEST_F(PluginDrawing, redrawNamesWhatIsWrong) {
    startDrawing("{kind = 'label', id = 'l', text = 'x'}",
                 "xoj.commands.add{id = 'wrong', label = 'Wrong', run = function()\n"
                 "  report(select(2, pcall(panel.redraw, panel, 'nothing')))\n"
                 "  report(select(2, pcall(panel.redraw, panel, 'l'))) end}");
    run("wrong");
    const Lines lines = output();
    ASSERT_EQ(lines.size(), 2U);
    EXPECT_NE(lines[0].find("there is no block with the id \"nothing\""), std::string::npos) << lines[0];
    EXPECT_NE(lines[1].find("\"l\" is no drawing"), std::string::npos) << lines[1];
}

TEST_F(PluginDrawing, theContentSetAgainKeepsTheWidgetAndDrawsAgain) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = red}",
                 "xoj.commands.add{id = 'set', label = 'Set', run = function() panel:setContent{\n"
                 "  {kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = function(a)\n"
                 "     report('draw again'); return { { kind = 'path', points = {0, 0, a.width, 0, a.width, 90},\n"
                 "     fill = 0x0000ff } } end} } end}");
    ASSERT_TRUE(shows(0xffff0000));
    GtkWidget* before = drawing();
    run("set");
    EXPECT_TRUE(xoj::test::waitFor([&]() { return pixel(100, 5) == 0xff0000ff; }, 5));
    EXPECT_EQ(drawing(), before);
}

TEST_F(PluginDrawing, aPanelWhichIsNotShownIsNotDrawn) {
    addPlugin("calltest",
              "local panel = xoj.panels.add{id = 'p', label = 'P', icon = 'view-list-symbolic'}\n"
              "panel:setContent{ {kind = 'drawing', id = 'g', label = 'Graph', height = 50, draw = function()\n"
              "  report('draw') return {} end} }\n",
              "api=2\n");
    startWindow();
    pause();
    EXPECT_EQ(calls(), 0U);
    EXPECT_EQ(output().size(), 0U);
    openPanel();
    pause();
    EXPECT_EQ(output(), Lines{"draw"});
    control->getSidebar()->selectTab(xoj::sidebar::PAGES_TAB);
    pause();
    openPanel();
    pause();
    EXPECT_EQ(output(), Lines{"draw"}) << "kept: nothing changed";
}

TEST_F(PluginDrawing, anAreaScrolledOutIsDrawnWhenItComes) {
    startDrawing("{kind = 'label', text = ('line\\n'):rep(200)},\n"
                 "{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = red}");
    pause();
    EXPECT_EQ(calls(), 0U);
    GtkWidget* scroller = gtk_widget_get_ancestor(drawing(), GTK_TYPE_SCROLLED_WINDOW);
    ASSERT_TRUE(scroller);
    GtkAdjustment* down = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroller));
    gtk_adjustment_set_value(down, gtk_adjustment_get_upper(down));
    EXPECT_TRUE(shows(0xffff0000));
    EXPECT_EQ(calls(), 1U);
}

TEST_F(PluginDrawing, anotherScalePaintsAgainWithoutTheScript) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = red}");
    ASSERT_TRUE(shows(0xffff0000));
    area::setAreaScale(2);
    gtk_widget_queue_allocate(drawing());
    EXPECT_TRUE(xoj::test::waitFor(
            [&]() {
                return area::areaTexture(drawing()) && gdk_texture_get_height(area::areaTexture(drawing())) == 200;
            },
            5));
    EXPECT_EQ(calls(), 1U);
}

TEST_F(PluginDrawing, anotherThemeDrawsAgainWithItsColors) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = function(a)\n"
                 "  report('draw ' .. tostring(a.dark))\n"
                 "  return { { kind = 'path', points = {0, 0, a.width, 0, a.width, a.height, 0, a.height},\n"
                 "             fill = 'blue' } } end}");
    theme(false);
    ASSERT_TRUE(shows(0xff0252ad)) << std::hex << pixel(5, 5);
    theme(true);
    EXPECT_TRUE(shows(0xff84b7fe)) << std::hex << pixel(5, 5);
    EXPECT_EQ(output().back(), "draw true");
}

TEST_F(PluginDrawing, anErrorIsShownInPlaceAndNotRepeated) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = function()\n"
                 "  report('draw') return { {kind = 'path', points = {}}, {kind = 'path', points = 1} } end}",
                 "xoj.commands.add{id = 'again', label = 'Again', run = function() panel:redraw('g') end}");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !error().empty(); }, 5));
    EXPECT_NE(error().find("item 2 (path): \"points\" must be a list"), std::string::npos) << error();
    // Neither another size nor another theme asks again
    theme(false);
    pause();
    theme(true);
    gtk_widget_set_size_request(drawing(), -1, 130);
    pause();
    EXPECT_EQ(output(), Lines{"draw"});
    EXPECT_TRUE(messageDialogs().empty()) << "no box";
    run("again");
    pause();
    EXPECT_EQ(output(), (Lines{"draw", "draw"}));
}

TEST_F(PluginDrawing, anEndlessLoopIsStopped) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = function()\n"
                 "  while true do pcall(function() while true do end end) end end}");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !error().empty(); }, 10));
    EXPECT_NE(error().find("more than 50 ms"), std::string::npos) << error();
}

TEST_F(PluginDrawing, drawOnlyReadsAndDraws) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = function(a)\n"
                 "  for name, f in pairs{\n"
                 "    setContent = function() panel:setContent{} end,\n"
                 "    redraw = function() panel:redraw('g') end,\n"
                 "    setValue = function() panel:setValue('g', 1) end,\n"
                 "    focus = function() panel:focus('g') end,\n"
                 "    remove = function() panel:remove() end,\n"
                 "    add = function() xoj.panels.add{id = 'q', label = 'Q', icon = 'x'} end,\n"
                 "    dialog = function() xoj.dialog{title = 'x', fields = {}} end,\n"
                 "    toast = function() xoj.toast('x') end,\n"
                 "    timer = function() xoj.timer(100, function() end) end,\n"
                 "    edit = function() xoj.document.edit('x', function() end) end,\n"
                 "    command = function() xoj.commands.add{id = 'c', label = 'c', run = function() end} end,\n"
                 "    zoom = function() app.setZoom(2) end,\n"
                 "  } do\n"
                 "    local ok, message = pcall(f)\n"
                 "    report(name .. ' ' .. tostring(ok) .. ' ' .. tostring(message))\n"
                 "  end\n"
                 "  report('read ' .. xoj.document.pageCount() .. ' ' .. type(xoj.textSize('x')) .. ' '\n"
                 "         .. tostring(panel.value ~= nil))\n"
                 "  return {} end}",
                 "", "permissions=files,edit\n");
    pause();
    const Lines lines = output();
    ASSERT_EQ(lines.size(), 13U) << (lines.empty() ? "" : lines.back());
    for (size_t i = 0; i < 12; ++i) {
        EXPECT_NE(lines[i].find("cannot be used while a drawing is drawn"), std::string::npos) << lines[i];
    }
    EXPECT_EQ(lines.back(), "read 1 number true");
}

/// A text without a font, and xoj.textSize without one, have that of the area
TEST_F(PluginDrawing, textsHaveTheFontOfTheApp) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = function(a)\n"
                 "  local w, h = xoj.textSize('Wide words')\n"
                 "  local w2, h2 = xoj.textSize('Wide words', a.font)\n"
                 "  report(tostring(w == w2 and h == h2) .. ' ' .. tostring(a.font.size > 8 and a.font.size < 40))\n"
                 "  return { {kind = 'text', x = 0, y = 0, text = 'Wide words'} } end}");
    pause();
    EXPECT_EQ(output(), Lines{"true true"});
    EXPECT_EQ(error(), "");
}

TEST_F(PluginDrawing, wrongFieldsAreNamed) {
    startDrawing("{kind = 'label', text = 'x'}",
                 "local d = function() end\n"
                 "for _, block in ipairs{\n"
                 "  {kind = 'drawing', label = 'x', draw = d},\n"
                 "  {kind = 'drawing', id = 'g', draw = d},\n"
                 "  {kind = 'drawing', id = 'g', label = 'x'},\n"
                 "  {kind = 'drawing', id = 'g', label = 'x', draw = 5},\n"
                 "  {kind = 'drawing', id = 'g', label = 'x', draw = d, height = 5},\n"
                 "  {kind = 'drawing', id = 'g', label = 'x', draw = d, height = 0/0},\n"
                 "  {kind = 'drawing', id = 'g', label = 'x', draw = d, aspect = 100},\n"
                 "  {kind = 'drawing', id = 'g', label = 'x', draw = d, aspect = 1, height = 100},\n"
                 "  {kind = 'drawing', id = 'g', label = 'x', draw = d, bogus = d},\n"
                 "} do report(select(2, pcall(panel.setContent, panel, {block}))) end");
    const Lines lines = output();
    const char* const WANTED[] = {"needs an \"id\"",    "needs a \"label\"", "needs a \"draw\"",
                                  "must be a function", "from 20 to 2000",   "from 20 to 2000",
                                  "from 0.1 to 10",     "not both",          "bogus"};
    ASSERT_EQ(lines.size(), std::size(WANTED));
    for (size_t i = 0; i < std::size(WANTED); ++i) {
        EXPECT_NE(lines[i].find(WANTED[i]), std::string::npos) << lines[i];
    }
}

TEST_F(PluginDrawing, aPaintingBesideTheMainThreadIsShownWhenDone) {
    holdPaintings();
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = slow}",
                 std::string(GRADIENT) +
                         "xoj.commands.add{id = 'again', label = 'Again', run = function() panel:redraw('g') end}");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gate->arrived == 1; }, 5));
    EXPECT_EQ(area::areaTexture(drawing()), nullptr);
    run("again");
    run("again");
    pause();
    EXPECT_EQ(output(), Lines{"draw slow"}) << "not drawn again before the painting is done";
    gate->release();
    EXPECT_TRUE(xoj::test::waitFor([&]() { return output().size() == 2; }, 5));
    EXPECT_TRUE(xoj::test::waitFor([&]() { return pixel(100, 2) == 0xffff0000; }, 5));
}

TEST_F(PluginDrawing, aPaintingWhichTakesTooLongIsGivenUp) {
    area::setPaintBudget(std::chrono::milliseconds(300));
    holdPaintings();
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = slow}",
                 std::string(GRADIENT) +
                         "xoj.commands.add{id = 'again', label = 'Again', run = function() panel:redraw('g') end}");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !error().empty(); }, 5)) << "while the thread still paints";
    EXPECT_NE(error().find("Painting it takes longer than 0.3 seconds."), std::string::npos) << error();
    EXPECT_TRUE(area::areaIsPainting(drawing()));
    gate->release();
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !area::areaIsPainting(drawing()); }, 5));
    // Nothing paints or draws it again at each frame
    area::setAreaScale(2);
    gtk_widget_queue_allocate(drawing());
    pause();
    EXPECT_EQ(gate->arrived, 1);
    EXPECT_EQ(output(), Lines{"draw slow"});
    EXPECT_FALSE(error().empty());
    run("again");
    EXPECT_TRUE(xoj::test::waitFor([&]() { return error().empty() && pixel(150, 2) != 0; }, 5)) << error();
}

TEST_F(PluginDrawing, thePanelRemovedWhileItIsPainted) {
    holdPaintings();
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = slow}",
                 std::string(GRADIENT) +
                         "xoj.commands.add{id = 'away', label = 'Away', run = function() panel:remove() end}");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gate->arrived == 1; }, 5));
    run("away");
    pause();
    EXPECT_EQ(drawing(), nullptr);
    EXPECT_EQ(area::countAreas(), 0U) << "gone, not only out of sight";
    theme(false);  // what the area listened to says nothing to it any more
    pause();
    gate->release();
    pause();
    EXPECT_EQ(xoj::blocks::countPaintingsBeside(), 0U);
}

TEST_F(PluginDrawing, theContentReplacedWhileItIsPainted) {
    holdPaintings();
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = slow}",
                 std::string(GRADIENT) + "xoj.commands.add{id = 'away', label = 'Away', run = function()\n"
                                         "  panel:setContent{ {kind = 'label', text = 'gone'} } end}");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gate->arrived == 1; }, 5));
    run("away");
    pause();
    EXPECT_EQ(drawing(), nullptr);
    EXPECT_EQ(area::countAreas(), 0U) << "gone, not only out of sight";
    gate->release();
    pause();
}

TEST_F(PluginDrawing, thePluginSwitchedOffAndReloadedWhileItIsPainted) {
    holdPaintings();
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = slow}", GRADIENT);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gate->arrived == 1; }, 5));
    plugins().reload("calltest");
    pause();
    plugins().setOn("calltest", false);
    pause();
    EXPECT_EQ(drawing(), nullptr);
    EXPECT_EQ(area::countAreas(), 0U) << "gone, not only out of sight";
    gate->release();
    pause();
    EXPECT_EQ(xoj::blocks::countPaintingsBeside(), 0U);
}

TEST_F(PluginDrawing, theWindowClosedWhileItIsPainted) {
    holdPaintings();
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = slow}", GRADIENT);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gate->arrived == 1; }, 5));
    gtk_window_destroy(gtkWindow());
    runMainLoop(100);
    gate->release();
    EXPECT_TRUE(xoj::test::waitFor([]() { return xoj::blocks::countPaintingsBeside() == 0; }, 5));
    runMainLoop(100);
}

TEST_F(PluginDrawing, pixelsOutOfSightAreFreedAndPaintedAgainWithoutTheScript) {
    area::setKeepUnseen(std::chrono::milliseconds(50));
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = red}");
    ASSERT_TRUE(shows(0xffff0000));
    GtkWidget* kept = drawing();
    control->getSidebar()->selectTab(xoj::sidebar::PAGES_TAB);
    pause();
    EXPECT_EQ(area::areaTexture(kept), nullptr);
    openPanel();
    EXPECT_TRUE(shows(0xffff0000));
    EXPECT_EQ(calls(), 1U);
}

TEST_F(PluginDrawing, theAreasOfOnePluginShareALimitOfPixels) {
    startDrawing("{kind = 'drawing', id = 'a', label = 'A', height = 100, draw = red}",
                 "xoj.commands.add{id = 'two', label = 'Two', run = function() panel:setContent{\n"
                 "  {kind = 'drawing', id = 'a', label = 'A', height = 100, draw = red},\n"
                 "  {kind = 'drawing', id = 'b', label = 'B', height = 100, draw = red}} end}");
    ASSERT_TRUE(shows(0xffff0000));
    GdkTexture* one = area::areaTexture(drawing());
    area::setMaxTextureBytes(static_cast<size_t>(gdk_texture_get_width(one)) * 4 *
                             static_cast<size_t>(gdk_texture_get_height(one)) * 3 / 2);
    run("two");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !error(1).empty(); }, 5));
    EXPECT_EQ(error(1), "The drawings of this plugin take too much memory.");
    EXPECT_EQ(error(0), "");
}

TEST_F(PluginDrawing, onePluginPaintsTwoAtOnce) {
    holdPaintings();
    std::string content;
    for (int i = 0; i < 5; ++i) {
        content += "{kind = 'drawing', id = 'g" + std::to_string(i) + "', label = 'Graph', height = 30, draw = slow},";
    }
    startDrawing(content, GRADIENT);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gate->arrived == 2; }, 5));
    pause();
    EXPECT_EQ(gate->arrived, 2);
    gate->release();
    EXPECT_TRUE(xoj::test::waitFor([&]() { return gate->arrived == 5 && area::areaTexture(drawing(4)); }, 5));
}

TEST_F(PluginDrawing, whatIsPaintedIsPutOnTheScreen) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = red}");
    ASSERT_TRUE(shows(0xffff0000));
    EXPECT_EQ(nodes(GSK_TEXTURE_NODE), 1);
}

TEST_F(PluginDrawing, anotherSizeDrawsAgain) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = red}");
    ASSERT_TRUE(shows(0xffff0000));
    gtk_widget_set_size_request(drawing(), -1, 150);
    EXPECT_TRUE(xoj::test::waitFor(
            [&]() {
                return area::areaTexture(drawing()) && gdk_texture_get_height(area::areaTexture(drawing())) ==
                                                               150 * gtk_widget_get_scale_factor(drawing());
            },
            5));
    EXPECT_EQ(calls(), 2U);
}

TEST_F(PluginDrawing, theAspectIsWidthByHeight) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', aspect = 2, draw = red}");
    ASSERT_TRUE(shows(0xffff0000));
    EXPECT_NEAR(gtk_widget_get_height(drawing()), gtk_widget_get_width(drawing()) / 2.0, 1);
}

TEST_F(PluginDrawing, theWordsAreToldToAScreenReader) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = red}");
    ASSERT_TRUE(shows(0xffff0000));
    char* wrong = gtk_test_accessible_check_property(GTK_ACCESSIBLE(drawing()), GTK_ACCESSIBLE_PROPERTY_DESCRIPTION,
                                                     "a red box");
    EXPECT_EQ(wrong, nullptr) << wrong;
    g_free(wrong);
}

TEST_F(PluginDrawing, highContrastIsTold) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = function(a)\n"
                 "  report('draw ' .. tostring(a.highContrast)) return {} end}",
                 "xoj.commands.add{id = 'again', label = 'Again', run = function() panel:redraw('g') end}");
    pause();
    area::setHighContrast(true);
    run("again");
    pause();
    EXPECT_EQ(output(), (Lines{"draw false", "draw true"}));
}

TEST_F(PluginDrawing, pixelsOfAnotherPanelGiveWayToOneInSight) {
    startDrawing("{kind = 'drawing', id = 'a', label = 'A', height = 100, draw = red}",
                 "local q = xoj.panels.add{id = 'q', label = 'Q', icon = 'view-list-symbolic'}\n"
                 "q:setContent{ {kind = 'drawing', id = 'b', label = 'B', height = 100, draw = red} }");
    ASSERT_TRUE(shows(0xffff0000));
    const size_t one = area::claimedBytes();
    ASSERT_GT(one, 0U);
    area::setMaxTextureBytes(one * 3 / 2);
    openPanel("calltest.q");
    pause();
    EXPECT_EQ(area::claimedBytes(), one) << "those of the area out of sight are let go";
    EXPECT_EQ(error(0), "");
    EXPECT_EQ(error(1), "");
}

TEST_F(PluginDrawing, anAreaOutOfSightLetsGoOfWhatItCounts) {
    area::setKeepUnseen(std::chrono::milliseconds(50));
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = red}");
    ASSERT_TRUE(shows(0xffff0000));
    EXPECT_GT(area::claimedBytes(), 0U);
    control->getSidebar()->selectTab(xoj::sidebar::PAGES_TAB);
    pause();
    EXPECT_EQ(area::claimedBytes(), 0U);
}

TEST_F(PluginDrawing, anAreaWithoutRoomIsPaintedWhenThereIsSome) {
    startDrawing("{kind = 'drawing', id = 'a', label = 'A', height = 100, draw = red}",
                 "local function first(a) if GONE then error('gone') end return red(a) end\n"
                 "xoj.commands.add{id = 'two', label = 'Two', run = function() panel:setContent{\n"
                 "  {kind = 'drawing', id = 'a', label = 'A', height = 100, draw = first},\n"
                 "  {kind = 'drawing', id = 'b', label = 'B', height = 100, draw = red}} end}\n"
                 "xoj.commands.add{id = 'less', label = 'Less', run = function() GONE = true panel:redraw('a') end}");
    ASSERT_TRUE(shows(0xffff0000));
    area::setMaxTextureBytes(area::claimedBytes() * 3 / 2);
    run("two");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !error(1).empty(); }, 5));
    EXPECT_EQ(error(1), "The drawings of this plugin take too much memory.");
    EXPECT_EQ(error(0), "");
    // Only the first is drawn again, and lets go of its pixels: that is what wakes the second
    run("less");
    EXPECT_TRUE(shows(0xffff0000, 1)) << error(1);
    EXPECT_EQ(error(1), "");
}

TEST_F(PluginDrawing, anAreaJustBelowWhatIsSeenHasItsPicture) {
    startDrawing("{kind = 'label', text = ('line\\n'):rep(200)},\n"
                 "{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = red},\n"
                 "{kind = 'label', text = ('line\\n'):rep(200)}");
    pause();
    EXPECT_EQ(calls(), 0U);
    GtkWidget* scroller = gtk_widget_get_ancestor(drawing(), GTK_TYPE_SCROLLED_WINDOW);
    ASSERT_TRUE(scroller);
    GtkAdjustment* down = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroller));
    graphene_rect_t at;
    ASSERT_TRUE(gtk_widget_compute_bounds(drawing(), scroller, &at));
    const double seen = gtk_widget_get_height(scroller);
    // Its upper edge a quarter of the view below what is seen
    gtk_adjustment_set_value(down, gtk_adjustment_get_value(down) + at.origin.y - seen * 5 / 4);
    EXPECT_TRUE(shows(0xffff0000));
}

TEST_F(PluginDrawing, drawsAtMostOnceAFrame) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = red}",
                 "xoj.commands.add{id = 'again', label = 'Again', run = function() panel:redraw('g') end}");
    ASSERT_TRUE(shows(0xffff0000));
    pause();
    const size_t before = calls();
    const gint64 from = frame();
    // Far more often than there are frames
    for (const gint64 end = g_get_monotonic_time() + G_USEC_PER_SEC / 2; g_get_monotonic_time() < end;) {
        control->getCommands().run("calltest.again");
        g_main_context_iteration(nullptr, false);
        g_usleep(500);
    }
    const size_t drawn = calls() - before;
    const auto frames = static_cast<size_t>(frame() - from);
    EXPECT_LE(drawn, frames + 1) << "frames: " << frames;
    EXPECT_GT(drawn, 0U);
}

TEST_F(PluginDrawing, anotherScaleOfTheSurfacePaintsAgain) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = red}");
    ASSERT_TRUE(shows(0xffff0000));
    pause();
    area::setAreaScale(2);
    g_object_notify(G_OBJECT(gtk_native_get_surface(GTK_NATIVE(gtkWindow()))), "scale");
    EXPECT_TRUE(xoj::test::waitFor(
            [&]() {
                return area::areaTexture(drawing()) && gdk_texture_get_height(area::areaTexture(drawing())) == 200;
            },
            5));
}

TEST_F(PluginDrawing, aDrawingWantedWhileTheAppIsBusyComesAfterwards) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = red}",
                 "xoj.commands.add{id = 'again', label = 'Again', run = function() panel:redraw('g') end}");
    ASSERT_TRUE(shows(0xffff0000));
    pause();
    control->getCommands().run("calltest.again");
    control->block("test");
    pause();
    EXPECT_EQ(calls(), 1U);
    control->unblock("test");
    EXPECT_TRUE(xoj::test::waitFor([&]() { return calls() == 2; }, 5));
}

TEST_F(PluginDrawing, theSameErrorIsWrittenToTheLogOnce) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = function()\n"
                 "  report('draw') error('bad') end}",
                 "xoj.commands.add{id = 'again', label = 'Again', run = function() panel:redraw('g') end}");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !error().empty(); }, 5));
    int messages = 0;
    const auto old = g_log_set_default_handler(
            +[](const gchar*, GLogLevelFlags, const gchar* m, gpointer n) {
                *static_cast<int*>(n) += m && std::string(m).find("drawing \"Graph\"") != std::string::npos;
            },
            &messages);
    for (int i = 0; i < 3; ++i) {
        run("again");
        pause();
    }
    g_log_set_default_handler(old, nullptr);
    EXPECT_EQ(output().size(), 4U);
    EXPECT_EQ(messages, 0);
}

TEST_F(PluginDrawing, anErrorHasATitleAndALowAreaOneLine) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = bad}",
                 "function bad() error('bad') end\n"
                 "panel:setContent{ {kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = bad} }\n"
                 "xoj.commands.add{id = 'low', label = 'Low', run = function() panel:setContent{\n"
                 "  {kind = 'drawing', id = 'g', label = 'Graph', height = 20, draw = bad} } end}");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !error().empty(); }, 5));
    // The title in the color of text, the reason dimmed
    EXPECT_EQ(textColors().size(), 2U);
    run("low");
    pause();
    // One line, cut off: the title and the reason in one color
    EXPECT_EQ(textColors().size(), 1U);
    EXPECT_NE(gtk_widget_get_tooltip_text(drawing()), nullptr);
}

TEST_F(PluginDrawing, aPaintingWhichWasGivenUpIsNotShown) {
    area::setPaintBudget(std::chrono::milliseconds(300));
    holdPaintings();
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = slow}", GRADIENT);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !error().empty(); }, 5));
    area::setPaintBudget(std::chrono::seconds(5));
    gate->release();
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !area::areaIsPainting(drawing()); }, 5));
    pause();
    EXPECT_EQ(area::areaTexture(drawing()), nullptr);
    EXPECT_FALSE(error().empty());
}

/// The painting ends after it was given up and before its result arrives: the result says nothing any more. The area
/// stays one which is too slow for the main thread
TEST_F(PluginDrawing, theResultOfAGivenUpPaintingCountsForNothing) {
    area::setPaintBudget(std::chrono::milliseconds(500));
    holdPaintings();
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = slow}",
                 std::string(GRADIENT) + "xoj.commands.add{id = 'cheap', label = 'Cheap', run = function()\n"
                                         "  panel:setContent{ {kind = 'drawing', id = 'g', label = 'Graph', "
                                         "height = 100, draw = red} } end}");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gate->arrived == 1; }, 5));
    // Without the main loop: the time to give up comes, and the thread is done, before either is handled
    gate->release();
    g_usleep(G_USEC_PER_SEC);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !area::areaIsPainting(drawing()); }, 5));
    EXPECT_FALSE(error().empty());
    run("cheap");
    EXPECT_TRUE(shows(0xffff0000));
    EXPECT_EQ(gate->arrived, 2) << "painted beside the main thread";
}

TEST_F(PluginDrawing, withoutAThreadTheAreaSaysSo) {
    area::setNoThreads(true);
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = slow}", GRADIENT);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !error().empty(); }, 5));
    EXPECT_EQ(error(), "It cannot be painted: no thread can be started.");
    EXPECT_EQ(xoj::blocks::countPaintingsBeside(), 0U);
}

TEST_F(PluginDrawing, theFontOfTheAreaDoesNotStayAfterDraw) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = function()\n"
                 "  report('inside') return {} end}",
                 "local function size() local w, h = xoj.textSize('Wide words') return w .. ' ' .. h end\n"
                 "BEFORE = size()\n"
                 "xoj.commands.add{id = 'after', label = 'After', run = function() report(tostring(size() == BEFORE)) "
                 "end}");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !output().empty(); }, 5));
    run("after");
    EXPECT_EQ(output(), (Lines{"inside", "true"}));
}

TEST_F(PluginDrawing, aPictureCannotCallBackFromDraw) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = function()\n"
                 "  report(select(2, pcall(xoj.image, 'no.png', { onReady = function() end })))\n"
                 "  return {} end}");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !output().empty(); }, 5));
    EXPECT_NE(output()[0].find("\"onReady\" cannot be used while a drawing is drawn"), std::string::npos)
            << output()[0];
}

/// Every function which a script can reach: one which is allowed in draw is listed here, after it was read
TEST_F(PluginDrawing, whichFunctionsDrawCanCall) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 50, draw = function()\n"
                 "  if DONE then return end\n"
                 "  DONE = true\n"
                 "  local seen, allowed = {}, {}\n"
                 "  local function look(t, path)\n"
                 "    if seen[t] then return end\n"
                 "    seen[t] = true\n"
                 "    for k, f in pairs(t) do\n"
                 "      if type(f) == 'table' and k == '__index' then look(f, path)\n"
                 "      elseif type(f) == 'table' and type(k) == 'string' then look(f, path .. '.' .. k)\n"
                 "      elseif type(f) == 'function' then\n"
                 "        local ok, e = pcall(f)\n"
                 "        if ok or not tostring(e):find('while a drawing is drawn', 1, true) then\n"
                 "          allowed[#allowed + 1] = path .. '.' .. tostring(k) end\n"
                 "      end\n"
                 "    end\n"
                 "  end\n"
                 "  look(app, 'app') look(xoj, 'xoj')\n"
                 "  local p = xoj.document.page(1)\n"
                 "  look(getmetatable(p), 'Page') look(getmetatable(panel), 'Panel')\n"
                 "  look(getmetatable(p:layer(1)), 'Layer')\n"
                 "  table.sort(allowed)\n"
                 "  for _, name in ipairs(allowed) do report(name) end\n"
                 "  report('end') return {} end}",
                 "", "permissions=files,edit,processes\n");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !output().empty() && output().back() == "end"; }, 5)) << error();
    // These only read, or are removed functions which raise an error; xoj.image refuses "onReady"
    const Lines WANTED = {"Layer.__eq",
                          "Layer.__index",
                          "Layer.__methods.elements",
                          "Layer.__methods.exists",
                          "Layer.__tostring",
                          "Page.__eq",
                          "Page.__index",
                          "Page.__methods.elements",
                          "Page.__methods.exists",
                          "Page.__methods.layer",
                          "Page.__methods.layers",
                          "Page.__tostring",
                          "Panel.__index",
                          "Panel.__methods.value",
                          "app.getActionState",
                          "app.getColorPalette",
                          "app.getDisplayDpi",
                          "app.getDocumentStructure",
                          "app.getElementCount",
                          "app.getFilePath",
                          "app.getFolder",
                          "app.getFont",
                          "app.getFonts",
                          "app.getImages",
                          "app.getLinks",
                          "app.getPageLabel",
                          "app.getScrollPos",
                          "app.getSidebarPageNo",
                          "app.getStrokes",
                          "app.getTexts",
                          "app.getToolInfo",
                          "app.getZoom",
                          "app.layerAction",
                          "app.msgbox",
                          "app.saveAs",
                          "app.setSidebarPageNo",
                          "app.showFloatingToolbox",
                          "app.sidebarAction",
                          "app.uiAction",
                          "xoj.document.currentPage",
                          "xoj.document.elements",
                          "xoj.document.page",
                          "xoj.document.pageCount",
                          "xoj.document.pages",
                          "xoj.document.selectedPages",
                          "xoj.document.selection",
                          "xoj.image",
                          "xoj.json.decode",
                          "xoj.json.encode",
                          "xoj.json.list",
                          "xoj.plugin.permissions",
                          "xoj.plugin.readFile",
                          "xoj.settings.get",
                          "xoj.settings.names",
                          "xoj.textSize",
                          "end"};
    EXPECT_EQ(output(), WANTED);
}

/// The example of the guide is drawn without an error
TEST_F(PluginDrawing, theExampleOfTheGuide) {
    std::ifstream file(fs::path(__FILE__).parent_path() / "../../../docs/plugins/panels.md");
    const std::string page{std::istreambuf_iterator<char>(file), {}};
    size_t at = page.find("## Drawings");
    ASSERT_NE(at, std::string::npos);
    at = page.find("```lua\n", at) + 7;
    addPlugin("calltest", page.substr(at, page.find("```", at) - at), "api=2\npermissions=\n");
    startWindow();
    openPanel("calltest.bars");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return drawing() && area::areaTexture(drawing()); }, 5));
    EXPECT_EQ(error(), "");
}

/// Counts the messages about the drawings which hold `part`, while it is there
struct Messages {
    explicit Messages(const char* part): part(part), old(g_log_set_default_handler(&count, this)) {}
    ~Messages() { g_log_set_default_handler(old, nullptr); }
    static void count(const gchar*, GLogLevelFlags, const gchar* m, gpointer self) {
        auto* messages = static_cast<Messages*>(self);
        messages->seen += m && std::string(m).find(messages->part) != std::string::npos;
    }
    const std::string part;
    int seen = 0;
    GLogFunc old;
};

TEST_F(PluginDrawing, noRoomIsWrittenToTheLogOnce) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = red}",
                 "xoj.commands.add{id = 'again', label = 'Again', run = function() panel:redraw('g') end}");
    ASSERT_TRUE(shows(0xffff0000));
    Messages messages("too much memory");
    area::setMaxTextureBytes(100);
    for (int i = 0; i < 3; ++i) {
        run("again");
        pause();
    }
    EXPECT_EQ(calls(), 4U);
    EXPECT_EQ(messages.seen, 1);
}

TEST_F(PluginDrawing, tooSlowIsWrittenToTheLogOnce) {
    area::setPaintBudget(std::chrono::milliseconds(50));
    area::setBeforePainting([]() { g_usleep(200000); });
    Messages messages("takes longer than");
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = slow}",
                 std::string(GRADIENT) +
                         "xoj.commands.add{id = 'again', label = 'Again', run = function() panel:redraw('g') end}");
    for (int i = 0; i < 3; ++i) {
        ASSERT_TRUE(xoj::test::waitFor([&]() { return !error().empty() && !area::areaIsPainting(drawing()); }, 10));
        run("again");
        ASSERT_TRUE(xoj::test::waitFor([&]() { return output().size() == static_cast<size_t>(i) + 2; }, 10));
    }
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !error().empty() && !area::areaIsPainting(drawing()); }, 10));
    EXPECT_EQ(messages.seen, 1);
}

/// Room for one: the area which is seen gets it, not one which has just left the view
TEST_F(PluginDrawing, theAreaInSightGetsTheRoomOfOneWhichIsOnlyNear) {
    startDrawing("{kind = 'label', text = ('line\\n'):rep(100)}, block('a'), {kind = 'label', text = '\\n\\n\\n'},\n"
                 "block('b'), {kind = 'label', text = ('line\\n'):rep(100)}",
                 "function block(id) return {kind = 'drawing', id = id, label = id, height = 200, draw = red} end");
    GtkWidget* scroller = gtk_widget_get_ancestor(drawing(), GTK_TYPE_SCROLLED_WINDOW);
    ASSERT_TRUE(scroller);
    GtkAdjustment* down = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroller));
    const auto top = [&](int n) {
        graphene_rect_t at{};
        EXPECT_TRUE(gtk_widget_compute_bounds(drawing(n), scroller, &at));
        return static_cast<double>(at.origin.y);
    };
    area::setMaxTextureBytes(static_cast<size_t>(gtk_widget_get_width(drawing())) * 200 * 4 * 3 / 2);
    // The first at the top of the view
    gtk_adjustment_set_value(down, gtk_adjustment_get_value(down) + top(0));
    ASSERT_TRUE(shows(0xffff0000, 0)) << error(0);
    pause();
    // The second at the top: the first has just left
    gtk_adjustment_set_value(down, gtk_adjustment_get_value(down) + top(1) - 5);
    EXPECT_TRUE(shows(0xffff0000, 1)) << error(1);
    EXPECT_EQ(error(1), "");
    // And back, the first at the lower edge of the view and the second below it
    gtk_adjustment_set_value(down, gtk_adjustment_get_value(down) + top(0) - gtk_widget_get_height(scroller) + 200);
    EXPECT_TRUE(shows(0xffff0000, 0)) << error(0);
}

TEST_F(PluginDrawing, noFrameForAnAreaFarOutOfSight) {
    startDrawing("{kind = 'label', text = ('line\\n'):rep(200)},\n"
                 "{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = red}",
                 "xoj.commands.add{id = 'again', label = 'Again', run = function() panel:redraw('g') end}");
    // GTK 4.14 on X11 fades its scrollbars out 1.5 to 2.5 s after the window came, and quiet() may end before that
    g_object_set(gtk_settings_get_default(), "gtk-overlay-scrolling", false, nullptr);
    pause();
    ASSERT_TRUE(quiet());
    const gint64 from = frame();
    for (int i = 0; i < 10; ++i) {
        control->getCommands().run("calltest.again");
        runMainLoop(50);
    }
    EXPECT_LE(frame() - from, 2);
    EXPECT_EQ(calls(), 0U);
}

TEST_F(PluginDrawing, aHiddenWindowDrawsNothingAndComesBack) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = red}",
                 "xoj.commands.add{id = 'again', label = 'Again', run = function() panel:redraw('g') end}");
    ASSERT_TRUE(shows(0xffff0000));
    pause();
    const auto tellState = [&]() {
        g_object_notify(G_OBJECT(gtk_native_get_surface(GTK_NATIVE(gtkWindow()))), "state");
    };
    area::setWindowState(GDK_TOPLEVEL_STATE_MINIMIZED);
    tellState();
    pause();
    run("again");
    pause();
    EXPECT_EQ(calls(), 1U);
    // Nothing but the state says that it is back: no layout
    area::setWindowState(0);
    tellState();
    EXPECT_TRUE(xoj::test::waitFor([&]() { return calls() == 2; }, 5));
}

TEST_F(PluginDrawing, aBlockedAppIsNotPolled) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = red}",
                 "xoj.commands.add{id = 'again', label = 'Again', run = function() panel:redraw('g') end}");
    ASSERT_TRUE(shows(0xffff0000));
    pause();
    control->getCommands().run("calltest.again");
    control->block("test");
    // One which asks again every 100 ms makes a frame each time, and the window is never quiet
    EXPECT_TRUE(quiet());
    control->unblock("test");
    EXPECT_TRUE(xoj::test::waitFor([&]() { return calls() == 2; }, 5));
}

TEST_F(PluginDrawing, aDrawingWantedWhileAJobRunsComesAfterIt) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = red}",
                 "function work() panel:redraw('g') local t = os.clock() while os.clock() - t < 0.3 do end end");
    ASSERT_TRUE(shows(0xffff0000));
    pause();
    Plugin* plugin = const_cast<Plugin*>(plugins().find("calltest"));
    ASSERT_TRUE(plugin);
    lua_State* L = plugin->getLuaState();
    lua_getglobal(L, "work");
    PluginJob job;
    job.run = std::make_shared<LuaFunction>(*plugin, L);
    bool ended = false;
    job.done = [&ended](xoj::plugin::ScriptJob::End, const std::string&) { ended = true; };
    ASSERT_TRUE(plugin->startJob(std::move(job)));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return ended; }, 20));
    EXPECT_TRUE(xoj::test::waitFor([&]() { return calls() == 2; }, 5));
}

TEST_F(PluginDrawing, aPictureInOldColorsGoesWhileTheNewOneIsPainted) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = slow}", GRADIENT);
    theme(false);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return pixel(100, 2) == 0xffff0000; }, 5));
    pause();
    holdPaintings();
    theme(true);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gate->arrived == 1; }, 5));
    EXPECT_EQ(area::areaTexture(drawing()), nullptr);
    gate->release();
    EXPECT_TRUE(xoj::test::waitFor([&]() { return pixel(100, 2) == 0xffff0000; }, 5));
}

/// A painter of the test, without a script
struct Counting: xoj::blocks::AreaPainter {
    mutable std::vector<gint64> drawnIn;  ///< The frame of each draw
    mutable int asked = 0;                ///< How often it was asked to say when it is free
    bool busy = false;
    GtkWidget* area = nullptr;
    std::shared_ptr<std::atomic<size_t>> bytes = std::make_shared<std::atomic<size_t>>(0);
    std::optional<xoj::blocks::AreaDrawn> draw(const xoj::blocks::AreaLook&) const override {
        if (busy) {
            return std::nullopt;
        }
        drawnIn.push_back(gdk_frame_clock_get_frame_counter(gtk_widget_get_frame_clock(area)));
        return xoj::blocks::AreaDrawn{};
    }
    bool whenFree(std::function<void()>) const override {
        ++asked;
        return true;
    }
    std::shared_ptr<std::atomic<size_t>> textureBytes() const override { return bytes; }
    void note(const std::string&) const override {}
};

/// An area with a painter of the test in a scrolled window of its own, below `above` pixels
struct Alone {
    explicit Alone(int above) {
        painter->area = xoj::blocks::newDrawingArea(state);
        state->painter = painter;
        GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        GtkWidget* space = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_widget_set_size_request(space, -1, above);
        gtk_box_append(GTK_BOX(box), space);
        gtk_box_append(GTK_BOX(box), painter->area);
        GtkWidget* scroller = gtk_scrolled_window_new();
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), box);
        // No scrollbar, whose fading in would lay out further frames
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER, GTK_POLICY_EXTERNAL);
        down = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroller));
        window = gtk_window_new();
        gtk_window_set_default_size(GTK_WINDOW(window), 300, 400);
        gtk_window_set_child(GTK_WINDOW(window), scroller);
        xoj::blocks::updateDrawingArea(painter->area, "x", {100, std::nullopt});
        gtk_window_present(GTK_WINDOW(window));
    }
    ~Alone() { gtk_window_destroy(GTK_WINDOW(window)); }
    GdkFrameClock* clock() const { return gtk_widget_get_frame_clock(window); }
    void again() {
        state->wanted = true;
        xoj::blocks::pokeDrawingArea(painter->area);
    }

    std::shared_ptr<Counting> painter = std::make_shared<Counting>();
    std::shared_ptr<xoj::blocks::AreaState> state = std::make_shared<xoj::blocks::AreaState>();
    GtkWidget* window = nullptr;
    GtkAdjustment* down = nullptr;
};

/// Runs `then` once in the layout of the next frame, after the area, and has the clock lay out a second time
struct SecondLayout {
    SecondLayout(GdkFrameClock* clock, std::function<void()> then): clock(clock), then(std::move(then)) {
        id = g_signal_connect_data(clock, "layout", G_CALLBACK(+[](GdkFrameClock* c, SecondLayout* self) {
                                       const gint64 frame = gdk_frame_clock_get_frame_counter(c);
                                       if (!self->first) {
                                           self->first = frame;
                                           self->then();
                                           gdk_frame_clock_request_phase(c, GDK_FRAME_CLOCK_PHASE_LAYOUT);
                                       } else if (frame == self->first) {
                                           self->twice = true;
                                       }
                                   }),
                                   this, nullptr, G_CONNECT_AFTER);
        gdk_frame_clock_request_phase(clock, GDK_FRAME_CLOCK_PHASE_LAYOUT);
    }
    ~SecondLayout() { g_signal_handler_disconnect(clock, id); }
    GdkFrameClock* clock;
    std::function<void()> then;
    gulong id = 0;
    gint64 first = 0;
    bool twice = false;  ///< There was a second layout in one frame
};

TEST_F(PluginDrawing, aSecondLayoutOfAFrameDoesNotDrawTwice) {
    startDrawing("{kind = 'label', text = 'x'}");
    Alone alone(0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return alone.painter->drawnIn.size() == 1; }, 5));
    runMainLoop(100);
    alone.again();
    SecondLayout second(alone.clock(), [&]() { alone.again(); });
    ASSERT_TRUE(xoj::test::waitFor([&]() { return alone.painter->drawnIn.size() >= 3; }, 5));
    ASSERT_TRUE(second.twice) << "without it this test says nothing";
    const auto& drawn = alone.painter->drawnIn;
    EXPECT_EQ(std::set<gint64>(drawn.begin(), drawn.end()).size(), drawn.size());
}

TEST_F(PluginDrawing, anAreaWhichComesIntoSightInASecondLayoutIsDrawn) {
    startDrawing("{kind = 'label', text = 'x'}");
    Alone alone(3000);
    runMainLoop(200);
    ASSERT_TRUE(alone.painter->drawnIn.empty());
    // The area runs in the first layout and is not in sight; in the second it is
    alone.state->wanted = true;
    xoj::blocks::pokeDrawingArea(alone.painter->area);
    gtk_widget_queue_allocate(alone.painter->area);
    SecondLayout second(alone.clock(), [&]() { gtk_adjustment_set_value(alone.down, 3000); });
    EXPECT_TRUE(xoj::test::waitFor([&]() { return !alone.painter->drawnIn.empty(); }, 3));
    EXPECT_TRUE(second.twice) << "without it this test says nothing";
}

TEST_F(PluginDrawing, aBusyPainterIsAskedOnceToSayWhenItIsFree) {
    startDrawing("{kind = 'label', text = 'x'}");
    Alone alone(0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return alone.painter->drawnIn.size() == 1; }, 5));
    alone.painter->busy = true;
    for (int i = 0; i < 5; ++i) {
        alone.again();
        runMainLoop(50);
    }
    EXPECT_EQ(alone.painter->asked, 1);
}

/// Whether the last painting was slow is remembered: a light drawing after a slow one is painted beside too
TEST_F(PluginDrawing, afterASlowPaintingTheNextIsBesideToo) {
    static std::atomic<int> beside;
    beside = 0;
    area::setBeforePainting([]() { ++beside; });
    area::setPaintBudget(std::chrono::seconds(60));
    startDrawing(
            "{kind = 'drawing', id = 'g', label = 'Graph', height = 1000, draw = heavy}",
            "local first = true\n"
            "function heavy(a)\n"
            "  if not first then return { {kind = 'path', points = {0, 0, a.width, 0, a.width, 20}, fill = 'blue'} }, "
            "'x' end\n"
            "  first = false local items = {}\n"
            "  for i = 1, 150 do items[i] = {kind = 'path', points = {0, 0, a.width, 0, a.width, a.height, 0, "
            "a.height},\n"
            "    fill = {from = {x = 0, y = 0}, to = {x = a.width, y = a.height}, stops = {{color = 0}, "
            "{color = 255}}}} end\n"
            "  return items, 'x' end\n"
            "xoj.commands.add{id = 'again', label = 'Again', run = function() panel:redraw('g') end}");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return drawing() && area::areaTexture(drawing()); }, 60));
    EXPECT_EQ(beside, 1);
    run("again");
    EXPECT_TRUE(xoj::test::waitFor([&]() { return beside == 2; }, 10)) << "the light one is tried in the main thread";
}

TEST_F(PluginDrawing, anotherFontSizeOfTheDesktopDrawsAgain) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'Graph', height = 100, draw = function(a)\n"
                 "  report(('%.0f'):format(a.font.size)) return {}, 'x' end}");
    pause();
    ASSERT_EQ(output().size(), 1U);
    GtkSettings* settings = gtk_settings_get_default();
    int before = 0;
    g_object_get(settings, "gtk-xft-dpi", &before, nullptr);
    g_object_set(settings, "gtk-xft-dpi", 144 * 1024, nullptr);
    EXPECT_TRUE(xoj::test::waitFor([&]() { return output().size() == 2; }, 5));
    g_object_set(settings, "gtk-xft-dpi", 96 * 1024, nullptr);
    EXPECT_TRUE(xoj::test::waitFor([&]() { return output().size() == 3; }, 5));
    g_object_set(settings, "gtk-xft-dpi", before, nullptr);
}

}  // namespace
#endif
