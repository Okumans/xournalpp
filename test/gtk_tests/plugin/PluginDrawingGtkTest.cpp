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
#include <string>
#include <vector>

#include <adwaita.h>
#include <gtest/gtest.h>

#include "control/settings/Settings.h"
#include "gui/blocks/AreaPaint.h"
#include "gui/blocks/DrawingArea.h"
#include "gui/sidebar/BuiltInTabs.h"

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
};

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
    gtk_window_set_default_size(gtkWindow(), 1100, 600);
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
                 "  {kind = 'drawing', id = 'g', label = 'x', draw = d, press = d},\n"
                 "} do report(select(2, pcall(panel.setContent, panel, {block}))) end");
    const Lines lines = output();
    const char* const WANTED[] = {"needs an \"id\"",    "needs a \"label\"", "needs a \"draw\"",
                                  "must be a function", "from 20 to 2000",   "from 20 to 2000",
                                  "from 0.1 to 10",     "not both",          "press"};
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

TEST_F(PluginDrawing, onlySoManyArePaintedAtOnce) {
    holdPaintings();
    std::string content;
    for (int i = 0; i < 6; ++i) {
        content += "{kind = 'drawing', id = 'g" + std::to_string(i) + "', label = 'Graph', height = 30, draw = slow},";
    }
    startDrawing(content, GRADIENT);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gate->arrived == 4; }, 5));
    pause();
    EXPECT_EQ(gate->arrived, 4);
    gate->release();
    EXPECT_TRUE(xoj::test::waitFor([&]() { return gate->arrived == 6 && area::areaTexture(drawing(5)); }, 5));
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

}  // namespace
#endif
