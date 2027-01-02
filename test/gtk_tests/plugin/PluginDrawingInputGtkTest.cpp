/*
 * Xournal++
 *
 * Pointer, pen, touch, hover, double click, cursor, zoom and drag lifetime on the block "drawing"
 *
 * @license GNU GPLv2 or later
 */

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <adwaita.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/settings/Settings.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "gui/blocks/AreaClock.h"
#include "gui/blocks/AreaPaint.h"
#include "gui/blocks/DrawingArea.h"
#include "gui/inputdevices/InputContext.h"
#include "gui/widgets/HeldKeys.h"
#include "gui/widgets/XournalWidget.h"
#include "model/Drawing.h"
#include "plugin/Plugin.h"

#include "PanelDriver.h"
#include "RealInput.h"

#ifdef ENABLE_PLUGINS

namespace area = xoj::blocks::test;

namespace {

class PluginDrawingInput: public PanelTest {
protected:
    void SetUp() override { area::setPaintBudget(std::chrono::seconds(5)); }
    void TearDown() override {
        PanelTest::TearDown();
        xoj::test::waitFor([]() { return xoj::blocks::countPaintingsBeside() == 0; }, 10);
        area::setAreaScale(0);
        area::setPaintBudget(xoj::blocks::PAINT_BUDGET);
        area::setKeepUnseen(std::chrono::seconds(10));
        area::setMaxTextureBytes(xoj::blocks::MAX_TEXTURE_BYTES);
        adw_style_manager_set_color_scheme(adw_style_manager_get_default(), ADW_COLOR_SCHEME_DEFAULT);
        xoj::test::runMainLoop(20);
    }

    void theme(bool dark) const {
        control->getSettings()->setThemeVariant(dark ? THEME_VARIANT_FORCE_DARK : THEME_VARIANT_FORCE_LIGHT);
        control->getWindow()->updateColorscheme();
    }

    void onPage(bool down) {
        auto* widget = xournal->getWidget();
        InputEvent e;
        e.type = down ? BUTTON_PRESS_EVENT : BUTTON_RELEASE_EVENT;
        e.device = gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(widget)));
        e.deviceId = DeviceId(e.device);
        e.timestamp = static_cast<guint32>(pageEventTime += 50);
        const auto origin = xournal->getViewFor(0)->getPixelPosition();
        e.relative = e.absolute = {origin.x + 60.0, origin.y + 60.0};
        e.button = 1;
        e.deviceName = "pen";
        e.deviceClass = INPUT_DEVICE_PEN;
        GTK_XOURNAL(widget)->input->dispatchStylusEventForTest(e);
    }
    int pageEventTime = 1000;

    void startDrawing(const std::string& content, const std::string& more = "", const std::string& ini = "") {
        startWith("local panel = xoj.panels.add{id = 'p', label = 'P', icon = 'view-list-symbolic'}\n"
                  "DRAWN = 0\n"
                  "local function base(a)\n"
                  "  DRAWN = DRAWN + 1\n"
                  "  return { { kind = 'path', points = { 0, 0, a.width, 0, a.width, a.height, 0, a.height },\n"
                  "             fill = 0x204080 } }, 'box'\n"
                  "end\n" +
                          more + "\npanel:setContent{ " + content + " }\n",
                  ini);
    }

    GtkWidget* blockButton(const std::string& text) const {
        GtkWidget* lbl = label(text);
        return lbl ? gtk_widget_get_ancestor(lbl, GTK_TYPE_BUTTON) : nullptr;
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

    bool waitDrawn(int n = 0) const {
        const bool ok = xoj::test::waitFor([&]() { return drawing(n) && area::areaTexture(drawing(n)) != nullptr; }, 5);
        if (!ok) {
            GtkWidget* w = drawing(n);
            ADD_FAILURE() << "waitDrawn(" << n << ") timed out: widget=" << static_cast<void*>(w)
                          << " mapped=" << (w ? gtk_widget_get_mapped(w) : 0)
                          << " size=" << (w ? gtk_widget_get_width(w) : -1) << "x"
                          << (w ? gtk_widget_get_height(w) : -1)
                          << " painting=" << (w ? area::areaIsPainting(w) : false)
                          << " error=" << (w ? area::areaError(w) : "(none)");
        }
        return ok;
    }

    static guint controllerCount(GtkWidget* widget) {
        const xoj::util::GObjectSPtr<GListModel> all(gtk_widget_observe_controllers(widget), xoj::util::adopt);
        return g_list_model_get_n_items(all.get());
    }

    static GtkEventController* findController(GtkWidget* widget, GType type) {
        GtkEventController* found = nullptr;
        const xoj::util::GObjectSPtr<GListModel> all(gtk_widget_observe_controllers(widget), xoj::util::adopt);
        for (guint i = 0; i < g_list_model_get_n_items(all.get()); ++i) {
            auto* c = static_cast<GtkEventController*>(g_list_model_get_item(all.get(), i));
            if (!found && G_TYPE_CHECK_INSTANCE_TYPE(c, type)) {
                found = c;
            }
            g_object_unref(c);
        }
        return found;
    }

    int textureNodes(GtkWidget* w) const {
        int count = 0;
        GtkSnapshot* snapshot = gtk_snapshot_new();
        GTK_WIDGET_GET_CLASS(w)->snapshot(w, snapshot);
        GskRenderNode* root = gtk_snapshot_free_to_node(snapshot);
        if (root) {
            std::function<void(GskRenderNode*)> walk = [&](GskRenderNode* node) {
                if (gsk_render_node_get_node_type(node) == GSK_TEXTURE_NODE) {
                    ++count;
                }
                if (gsk_render_node_get_node_type(node) == GSK_CONTAINER_NODE) {
                    for (guint i = 0; i < gsk_container_node_get_n_children(node); ++i) {
                        walk(gsk_container_node_get_child(node, i));
                    }
                } else if (gsk_render_node_get_node_type(node) == GSK_TRANSFORM_NODE) {
                    walk(gsk_transform_node_get_child(node));
                } else if (gsk_render_node_get_node_type(node) == GSK_CLIP_NODE) {
                    walk(gsk_clip_node_get_child(node));
                }
            };
            walk(root);
            gsk_render_node_unref(root);
        }
        return count;
    }

    size_t countLinesWith(const std::string& prefix) const {
        size_t n = 0;
        for (const auto& line: output()) {
            n += line.starts_with(prefix);
        }
        return n;
    }

    /// Not output().back(): with a real pointer a `hover` may come after what a test waits for
    std::string lastLineWith(const std::string& prefix) const {
        std::string last;
        for (const auto& line: output()) {
            if (line.starts_with(prefix)) {
                last = line;
            }
        }
        return last;
    }

    static bool hasLine(const Lines& lines, const std::string& exact) {
        return std::find(lines.begin(), lines.end(), exact) != lines.end();
    }
};

TEST_F(PluginDrawingInput, moveReleaseCancelRequirePressAndMustBeFunctions) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'G', height = 80, draw = base}", R"LUA(
        local function check(name, opts)
            opts.kind = 'drawing'; opts.id = 'x'; opts.label = 'X'; opts.draw = base
            local ok, err = pcall(function() panel:setContent{ opts } end)
            report(name .. ' ' .. tostring(ok) .. ' ' .. tostring(err))
        end
        check('moveNoPress', { move = function() end })
        check('releaseNoPress', { release = function() end })
        check('cancelNoPress', { cancel = function() end })
        check('pressNotFn', { press = 42 })
        check('hoverNotFn', { hover = 'nope' })
        check('zoomNotFn', { zoom = true })
        check('badCursor', { cursor = 'rocket' })
    )LUA");
    ASSERT_TRUE(waitDrawn());
    const Lines lines = output();
    ASSERT_EQ(lines.size(), 7U);
    EXPECT_NE(lines[0].find("\"move\" needs \"press\""), std::string::npos) << lines[0];
    EXPECT_NE(lines[1].find("\"release\" needs \"press\""), std::string::npos) << lines[1];
    EXPECT_NE(lines[2].find("\"cancel\" needs \"press\""), std::string::npos) << lines[2];
    EXPECT_NE(lines[3].find("\"press\" must be a function"), std::string::npos) << lines[3];
    EXPECT_NE(lines[4].find("\"hover\" must be a function"), std::string::npos) << lines[4];
    EXPECT_NE(lines[5].find("\"zoom\" must be a function"), std::string::npos) << lines[5];
    EXPECT_NE(lines[6].find("cursor = \"rocket\""), std::string::npos) << lines[6];
}

TEST_F(PluginDrawingInput, cursorOptionSetsAndResetsWidgetCursor) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'G', height = 80, draw = base}", R"LUA(
        local function setC(c)
            panel:setContent{ { kind = 'drawing', id = 'g', label = 'G', height = 80, draw = base, cursor = c } }
        end
        for _, c in ipairs{ 'arrow', 'crosshair', 'pointer', 'text', 'move', 'none' } do
            xoj.commands.add{ id = 'c_' .. c, label = c, run = function() setC(c) end }
        end
        xoj.commands.add{ id = 'c_nil', label = 'nil', run = function() setC(nil) end }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    EXPECT_EQ(gtk_widget_get_cursor(drawing()), nullptr);

    const std::pair<const char*, const char*> expected[] = {
            {"c_arrow", "default"}, {"c_crosshair", "crosshair"}, {"c_pointer", "pointer"},
            {"c_text", "text"},     {"c_move", "move"},           {"c_none", "none"},
    };
    for (const auto& [cmd, css]: expected) {
        run(cmd);
        GdkCursor* cursor = gtk_widget_get_cursor(drawing());
        ASSERT_NE(cursor, nullptr) << cmd;
        EXPECT_STREQ(gdk_cursor_get_name(cursor), css) << cmd;
    }
    run("c_nil");
    EXPECT_EQ(gtk_widget_get_cursor(drawing()), nullptr);
}

TEST_F(PluginDrawingInput, areaWithoutHandlersAttachesNoControllers) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'G', height = 80, draw = base}", R"LUA(
        xoj.commands.add{ id = 'add', label = 'Add', run = function()
            panel:setContent{ { kind = 'drawing', id = 'g', label = 'G', height = 80, draw = base,
                                press = function() end, hover = function() end, zoom = function() end } }
        end }
        xoj.commands.add{ id = 'clear', label = 'Clear', run = function()
            panel:setContent{ { kind = 'drawing', id = 'g', label = 'G', height = 80, draw = base } }
        end }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    EXPECT_EQ(controllerCount(drawing()), 0U);
    run("add");
    EXPECT_GT(controllerCount(drawing()), 0U);
    run("clear");
    EXPECT_EQ(controllerCount(drawing()), 0U);
}

/// Else the click, which claims the pointer, ends the drag gesture, and no `move` ever comes from a real device
TEST_F(PluginDrawingInput, allGesturesOfAnAreaAreInOneGroup) {
    startDrawing("{kind = 'drawing', id = 'g', label = 'G', height = 80, draw = base, press = function() end}", R"LUA(
        local function show(id, zoom, press, key)
            xoj.commands.add{ id = id, label = id, run = function()
                panel:setContent{ { kind = 'drawing', id = 'g', label = 'G', height = 80, draw = base, zoom = zoom,
                                    press = press, key = key } }
            end }
        end
        local function f() end
        show('zoomOnly', f, nil, nil)
        show('both', f, f, nil)
        show('keyAndZoom', f, nil, f)
    )LUA");
    ASSERT_TRUE(waitDrawn());
    const auto check = [this](const char* when) {
        GtkEventController* click = findController(drawing(), GTK_TYPE_GESTURE_CLICK);
        GtkEventController* drag = findController(drawing(), GTK_TYPE_GESTURE_DRAG);
        GtkEventController* zoom = findController(drawing(), GTK_TYPE_GESTURE_ZOOM);
        ASSERT_TRUE(click && drag && zoom) << when;
        EXPECT_TRUE(gtk_gesture_is_grouped_with(GTK_GESTURE(click), GTK_GESTURE(drag))) << when;
        EXPECT_TRUE(gtk_gesture_is_grouped_with(GTK_GESTURE(click), GTK_GESTURE(zoom))) << when;
    };
    check("press from the start");
    run("zoomOnly");
    run("both");
    check("press added to an area with zoom");
    // Key + zoom without press: focus click must not block zoom gesture
    run("keyAndZoom");
    EXPECT_TRUE(findController(drawing(), GTK_TYPE_GESTURE_CLICK) != nullptr);
    EXPECT_TRUE(findController(drawing(), GTK_TYPE_GESTURE_ZOOM) != nullptr);
    EXPECT_FALSE(gtk_gesture_is_grouped_with(GTK_GESTURE(findController(drawing(), GTK_TYPE_GESTURE_CLICK)),
                                             GTK_GESTURE(findController(drawing(), GTK_TYPE_GESTURE_ZOOM))));
}

TEST_F(PluginDrawingInput, noCallbackRunsInsideGtkEventAndEventsCarrySize) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          press = function(e, g)
              g.k = 'ok'
              report(('press %.0f,%.0f start=%.0f,%.0f size=%dx%d clicks=%d force=%.1f dev=%s'):format(
                  e.x, e.y, e.start.x, e.start.y, e.width, e.height, e.clicks, e.force, e.device))
          end,
          move = function(e, g)
              report(('move %.0f,%.0f start=%.0f,%.0f size=%dx%d clicks=%d g=%s'):format(
                  e.x, e.y, e.start.x, e.start.y, e.width, e.height, e.clicks, tostring(g.k)))
          end,
          release = function(e, g)
              report(('release %.0f,%.0f start=%.0f,%.0f size=%dx%d clicks=%d g=%s'):format(
                  e.x, e.y, e.start.x, e.start.y, e.width, e.height, e.clicks, tostring(g.k)))
          end,
          hover = function(e)
              report(('hover %.0f,%.0f size=%dx%d dev=%s'):format(e.x, e.y, e.width, e.height, e.device))
          end }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    const int width = gtk_widget_get_width(w);
    const int height = gtk_widget_get_height(w);
    ASSERT_GT(width, 40);
    ASSERT_EQ(height, 100);

    GtkEventController* motion = findController(w, GTK_TYPE_EVENT_CONTROLLER_MOTION);
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    GtkEventController* drag = findController(w, GTK_TYPE_GESTURE_DRAG);
    ASSERT_TRUE(motion && click && drag);

    g_signal_emit_by_name(motion, "enter", 12.0, 24.0);
    EXPECT_TRUE(output().empty()) << "hover must not run synchronously inside GTK enter";
    ASSERT_TRUE(xoj::test::waitFor([&]() { return output().size() == 1; }, 3));
    EXPECT_EQ(output().back(), "hover 12,24 size=" + std::to_string(width) + "x100 dev=mouse");

    g_signal_emit_by_name(click, "pressed", 2, 15.0, 25.0);
    EXPECT_EQ(output().size(), 1U) << "press must not run synchronously inside GTK pressed";
    ASSERT_TRUE(xoj::test::waitFor([&]() { return output().size() == 2; }, 3));
    EXPECT_EQ(output().back(),
              "press 15,25 start=15,25 size=" + std::to_string(width) + "x100 clicks=2 force=1.0 dev=mouse");

    g_signal_emit_by_name(drag, "drag-update", 30.0, 40.0);
    EXPECT_EQ(output().size(), 2U) << "move must not run synchronously inside GTK drag-update";
    ASSERT_TRUE(xoj::test::waitFor([&]() { return output().size() == 3; }, 3));
    EXPECT_EQ(output().back(), "move 45,65 start=15,25 size=" + std::to_string(width) + "x100 clicks=2 g=ok");

    // Dragging outside the widget gives negative or > height coordinates
    g_signal_emit_by_name(drag, "drag-update", -30.0, 120.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return output().size() == 4; }, 3));
    EXPECT_EQ(output().back(), "move -15,145 start=15,25 size=" + std::to_string(width) + "x100 clicks=2 g=ok");

    // Primary button only: secondary/middle buttons belong to the app
    EXPECT_EQ(gtk_gesture_single_get_button(GTK_GESTURE_SINGLE(click)), GDK_BUTTON_PRIMARY);
    EXPECT_EQ(gtk_gesture_single_get_button(GTK_GESTURE_SINGLE(drag)), GDK_BUTTON_PRIMARY);

    g_signal_emit_by_name(click, "released", 2, 50.0, 70.0);
    EXPECT_EQ(output().size(), 4U) << "release must not run synchronously inside GTK released";
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("release ") == 1; }, 3));
    EXPECT_TRUE(hasLine(output(), "release 50,70 start=15,25 size=" + std::to_string(width) + "x100 clicks=2 g=ok"));
}

TEST_F(PluginDrawingInput, movesAreBundledPerFrameAndNoPointLostAtRelease) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          press = function(e) report(('press %.0f,%.0f'):format(e.x, e.y)) end,
          move = function(e) report(('move %.0f,%.0f'):format(e.x, e.y)) end }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    GtkEventController* drag = findController(w, GTK_TYPE_GESTURE_DRAG);
    ASSERT_TRUE(click && drag);

    // 25 drag-updates before the next frame must bundle into 1 move at the last position
    g_signal_emit_by_name(click, "pressed", 1, 10.0, 10.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return output().size() == 1; }, 3));
    for (int i = 1; i <= 25; ++i) {
        g_signal_emit_by_name(drag, "drag-update", static_cast<double>(i * 2), static_cast<double>(i * 3));
    }
    ASSERT_TRUE(xoj::test::waitFor([&]() { return output().size() == 2; }, 3));
    xoj::test::runMainLoop(80);
    EXPECT_EQ(output().size(), 2U);
    EXPECT_EQ(output()[1], "move 60,85");
    g_signal_emit_by_name(click, "released", 1, 60.0, 85.0);
    settle();

    // Fast press + move + release before any frame: the final move must not be lost (no release handler)
    g_signal_emit_by_name(click, "pressed", 1, 5.0, 5.0);
    g_signal_emit_by_name(drag, "drag-update", 20.0, 30.0);
    g_signal_emit_by_name(drag, "drag-update", 40.0, 50.0);
    g_signal_emit_by_name(click, "released", 1, 45.0, 55.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return output().size() >= 4; }, 3));
    xoj::test::runMainLoop(80);
    EXPECT_EQ(output(), (Lines{"press 10,10", "move 60,85", "press 5,5", "move 45,55"}));
}

TEST_F(PluginDrawingInput, dragSurvivesSetContentAndKeepsTableG) {
    startWith(R"LUA(
        local panel = xoj.panels.add{ id = 'p', label = 'P', icon = 'view-list-symbolic' }
        local function base(a)
            return { { kind = 'path', points = { 0, 0, a.width, 0, a.width, a.height, 0, a.height }, fill = 0x204080 } }, 'box'
        end
        local gen = 0
        local function show()
            gen = gen + 1
            local myGen = gen
            panel:setContent{
                { kind = 'drawing', id = 'wheel', label = 'Wheel', height = 100, draw = base,
                  press = function(e, g)
                      g.bar = true
                      g.seq = { 'p' .. myGen }
                      report('press gen=' .. myGen)
                      show()
                  end,
                  move = function(e, g)
                      g.seq[#g.seq + 1] = 'm' .. myGen
                      report('move gen=' .. myGen .. ' bar=' .. tostring(g.bar) .. ' x=' .. math.floor(e.x))
                      show()
                  end,
                  release = function(e, g)
                      report('release gen=' .. myGen .. ' bar=' .. tostring(g.bar) .. ' seq=' .. table.concat(g.seq, ','))
                  end },
                { kind = 'label', text = 'gen ' .. myGen },
            }
        end
        show()
    )LUA");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    GtkEventController* drag = findController(w, GTK_TYPE_GESTURE_DRAG);
    ASSERT_TRUE(click && drag);

    g_signal_emit_by_name(click, "pressed", 1, 20.0, 20.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return output().size() == 1; }, 3));
    settle();
    EXPECT_EQ(drawing(), w) << "widget must be kept across setContent";

    g_signal_emit_by_name(drag, "drag-update", 15.0, 0.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return output().size() == 2; }, 3));
    settle();

    g_signal_emit_by_name(click, "released", 1, 35.0, 20.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return output().size() == 3; }, 3));
    EXPECT_EQ(output(), (Lines{"press gen=1", "move gen=2 bar=true x=35", "release gen=3 bar=true seq=p1,m2"}));
}

TEST_F(PluginDrawingInput, hoverOverlayIsBoundedAndDoesNotRedrawBase) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 140, draw = base,
          hover = function(e)
              if e.x < 40 then
                  return { { kind = 'shape', shape = 'rectangle', x = 10, y = 20, width = 12, height = 14,
                             fill = 'blue', color = 'text' } }
              elseif e.x < 80 then
                  report('hover-nil')
                  return nil  -- keep previous overlay
              elseif e.x < 120 then
                  return false  -- remove overlay
              else
                  return { { kind = 'shape', shape = 'rectangle', x = 30, y = 30, width = 10, height = 10,
                             fill = 0x00ff00 } }
              end
          end,
          press = function() end }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    ASSERT_EQ(textureNodes(w), 1);
    const int drawnBefore = [this]() {
        Plugin* p = const_cast<Plugin*>(plugins().find("calltest"));
        lua_State* L = p->getLuaState();
        lua_getglobal(L, "DRAWN");
        const int n = static_cast<int>(lua_tointeger(L, -1));
        lua_pop(L, 1);
        return n;
    }();

    GtkEventController* motion = findController(w, GTK_TYPE_EVENT_CONTROLLER_MOTION);
    ASSERT_TRUE(motion);
    g_signal_emit_by_name(motion, "motion", 20.0, 25.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return area::areaOverlayTexture(w) != nullptr; }, 3));

    GdkTexture* ov = area::areaOverlayTexture(w);
    // Bounded to the item's box (12x14 + padding), much smaller than the 140px-tall area
    EXPECT_LT(gdk_texture_get_width(ov), gtk_widget_get_width(w) / 2);
    EXPECT_LT(gdk_texture_get_height(ov), 50);
    int ox = -1, oy = -1;
    area::areaOverlayOrigin(w, ox, oy);
    EXPECT_GT(ox, 0);
    EXPECT_GT(oy, 10);
    EXPECT_EQ(textureNodes(w), 2) << "snapshot must draw both base texture and overlay texture";

    // Base drawing must NOT have been redrawn for hover
    {
        Plugin* p = const_cast<Plugin*>(plugins().find("calltest"));
        lua_State* L = p->getLuaState();
        lua_getglobal(L, "DRAWN");
        EXPECT_EQ(lua_tointeger(L, -1), drawnBefore);
        lua_pop(L, 1);
    }

    // Scale change repaints overlay without Lua
    area::setAreaScale(2);
    gtk_widget_queue_allocate(w);
    ASSERT_TRUE(xoj::test::waitFor(
            [&]() {
                GdkTexture* t = area::areaOverlayTexture(w);
                return t && gdk_texture_get_width(t) > 24;
            },
            3));
    area::setAreaScale(0);

    // nil keeps overlay
    g_signal_emit_by_name(motion, "motion", 60.0, 25.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("hover-nil") == 1; }, 3));
    EXPECT_NE(area::areaOverlayTexture(w), nullptr);

    // false removes overlay
    g_signal_emit_by_name(motion, "motion", 100.0, 25.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return area::areaOverlayTexture(w) == nullptr; }, 3));

    // Re-show, then leave clears overlay
    g_signal_emit_by_name(motion, "motion", 130.0, 25.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return area::areaOverlayTexture(w) != nullptr; }, 3));
    g_signal_emit_by_name(motion, "leave");
    EXPECT_EQ(area::areaOverlayTexture(w), nullptr);

    // Re-show, then press clears overlay automatically
    g_signal_emit_by_name(motion, "motion", 130.0, 25.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return area::areaOverlayTexture(w) != nullptr; }, 3));
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    g_signal_emit_by_name(click, "pressed", 1, 130.0, 25.0);
    EXPECT_EQ(area::areaOverlayTexture(w), nullptr);
    g_signal_emit_by_name(click, "released", 1, 130.0, 25.0);
    settle();
}

TEST_F(PluginDrawingInput, rehoverAfterDrawAndReleaseAndNoLoopWhenHoverRedraws) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = function(a)
              DRAWN = DRAWN + 1
              report('draw ' .. DRAWN)
              return base(a)
          end,
          press = function() report('press') end,
          release = function() report('release') end,
          hover = function(e)
              HOVERED = (HOVERED or 0) + 1
              report('hover ' .. HOVERED .. ' ' .. math.floor(e.x) .. ',' .. math.floor(e.y))
              if ASK_REDRAW then
                  panel:redraw('g')
              end
          end }
    )LUA",
                 "ASK_REDRAW = false\n"
                 "xoj.commands.add{ id = 'again', label = 'Again', run = function() panel:redraw('g') end }\n"
                 "xoj.commands.add{ id = 'loop', label = 'Loop', run = function() ASK_REDRAW = true end }");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    GtkEventController* motion = findController(w, GTK_TYPE_EVENT_CONTROLLER_MOTION);
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    ASSERT_TRUE(motion && click);

    g_signal_emit_by_name(motion, "enter", 33.0, 44.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("hover ") == 1; }, 3));

    // External redraw triggers draw and then one re-hover at (33, 44)
    run("again");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("hover ") == 2; }, 3));
    EXPECT_EQ(output().back(), "hover 2 33,44");

    // Drag & release while pointer inside triggers one re-hover
    g_signal_emit_by_name(click, "pressed", 1, 33.0, 44.0);
    g_signal_emit_by_name(click, "released", 1, 33.0, 44.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("hover ") == 3; }, 3));

    // Hover asking for redraw must NOT re-trigger hover in a loop
    run("loop");
    g_signal_emit_by_name(motion, "motion", 55.0, 66.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("draw ") == 3; }, 3));
    xoj::test::runMainLoop(250);
    EXPECT_EQ(countLinesWith("hover "), 4U) << "hover redrawing must not loop";
    EXPECT_EQ(countLinesWith("draw "), 3U);
}

TEST_F(PluginDrawingInput, plainWheelPropagatesAndZoomHandlesPinch) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          press = function(e, g) g.k = 1; report('press') end,
          cancel = function(g) report('cancel ' .. tostring(g.k)) end,
          zoom = function(e)
              report(('zoom %.2f dx=%.0f dy=%.0f size=%dx%d'):format(e.factor, e.dx, e.dy, e.width, e.height))
          end }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    GtkEventController* scroll = findController(w, GTK_TYPE_EVENT_CONTROLLER_SCROLL);
    ASSERT_TRUE(scroll);

    // Without Ctrl, scroll controller must return GDK_EVENT_PROPAGATE (FALSE) so the panel scrolls
    gboolean handled = TRUE;
    g_signal_emit_by_name(scroll, "scroll", 0.0, 1.0, &handled);
    EXPECT_FALSE(handled) << "plain wheel must propagate to the panel's GtkScrolledWindow";
    EXPECT_FALSE(area::areaWheel(w, 1.0, false, 30.0, 40.0));
    xoj::test::runMainLoop(80);
    EXPECT_TRUE(output().empty());

    // Ctrl + wheel is consumed and invokes zoom asynchronously with factor > 1 (up) and < 1 (down)
    EXPECT_TRUE(area::areaWheel(w, -1.0, true, 30.0, 40.0));
    EXPECT_TRUE(output().empty()) << "zoom must not run synchronously inside scroll";
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("zoom ") == 1; }, 3));
    EXPECT_EQ(output().back(), "zoom 1.25 dx=0 dy=0 size=" + std::to_string(gtk_widget_get_width(w)) + "x100");
    EXPECT_TRUE(area::areaWheel(w, 1.0, true, 30.0, 40.0));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("zoom ") == 2; }, 3));
    EXPECT_EQ(output().back(), "zoom 0.80 dx=0 dy=0 size=" + std::to_string(gtk_widget_get_width(w)) + "x100");

    // A second finger (pinch begin) during an active drag cancels the drag and then zooms
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    ASSERT_TRUE(click);
    g_signal_emit_by_name(click, "pressed", 1, 20.0, 20.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("press") == 1; }, 3));
    area::areaPinchBegin(w, 40.0, 50.0);
    area::areaPinchChange(w, 1.5, 45.0, 60.0);
    area::areaPinchChange(w, 2.0, 55.0, 65.0);
    area::areaPinchEnd(w);
    ASSERT_TRUE(
            xoj::test::waitFor([&]() { return countLinesWith("zoom ") == 3 && countLinesWith("cancel ") == 1; }, 3));
    EXPECT_TRUE(hasLine(output(), "cancel 1"));
    EXPECT_TRUE(hasLine(output(), "zoom 2.00 dx=15 dy=15 size=" + std::to_string(gtk_widget_get_width(w)) + "x100"))
            << output().back();
}

TEST_F(PluginDrawingInput, externalDisableDuringDragDoesNotCallDisabledPlugin) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          press = function(e, g) g.k = 1; report('press') end,
          cancel = function() report('cancel-after-off') end,
          release = function() report('release-after-off') end }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    g_signal_emit_by_name(click, "pressed", 1, 10.0, 10.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return output().size() == 1; }, 3));
    plugins().setOn("calltest", false);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return drawing() == nullptr; }, 5));
    xoj::test::runMainLoop(150);
    EXPECT_EQ(output(), Lines{"press"});
}

TEST_F(PluginDrawingInput, idleAreaWithHandlersProducesNoFrames) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          press = function() end, move = function() end, release = function() end,
          hover = function() end, zoom = function() end }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    g_object_set(gtk_settings_get_default(), "gtk-overlay-scrolling", FALSE, nullptr);
    GdkFrameClock* clock = gtk_widget_get_frame_clock(GTK_WIDGET(gtkWindow()));
    bool quiet = false;
    for (int i = 0; i < 15 && !quiet; ++i) {
        const gint64 before = gdk_frame_clock_get_frame_counter(clock);
        xoj::test::runMainLoop(400);
        quiet = gdk_frame_clock_get_frame_counter(clock) == before;
    }
    EXPECT_TRUE(quiet) << "idle area with handlers must not wake frames";
    gtk_settings_reset_property(gtk_settings_get_default(), "gtk-overlay-scrolling");
}

TEST_F(PluginDrawingInput, releaseClosingDocumentDoesNotCrash) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          press = function() end,
          release = function()
              report('newfile')
              app.activateAction('new-file')
          end }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    g_signal_emit_by_name(click, "pressed", 1, 10.0, 10.0);
    g_signal_emit_by_name(click, "released", 1, 10.0, 10.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return output().size() == 1; }, 3));
    EXPECT_EQ(output()[0], "newfile");
}

TEST_F(PluginDrawingInput, cancelTriggersOnEscapeBlockRemovedWindowLostAndAppBlocked) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          press = function(e, g)
              g.tag = 'held'
              report('press')
              return { { kind = 'shape', shape = 'rectangle', x = 5, y = 5, width = 20, height = 20, fill = 'red' } }
          end,
          release = function() report('release') end,
          cancel = function(g) report('cancel ' .. tostring(g.tag)) end }
    )LUA",
                 "xoj.commands.add{ id = 'drop', label = 'Drop', run = function() panel:setContent{} end }");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    ASSERT_TRUE(click);

    // 1. Escape during drag cancels drag, removes overlay, does not call release
    g_signal_emit_by_name(click, "pressed", 1, 20.0, 20.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return area::areaOverlayTexture(w) != nullptr; }, 3));
    EXPECT_TRUE(keyDown(GDK_KEY_Escape));
    EXPECT_EQ(area::areaOverlayTexture(w), nullptr) << "overlay must be removed before cancel";
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("cancel ") == 1; }, 3));
    EXPECT_EQ(output().back(), "cancel held");
    EXPECT_EQ(countLinesWith("release"), 0U);

    // 2. App blocked during drag -> release becomes cancel once unblocked
    g_signal_emit_by_name(click, "pressed", 1, 20.0, 20.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("press") == 2; }, 3));
    control->block("busy");
    g_signal_emit_by_name(click, "released", 1, 25.0, 25.0);
    xoj::test::runMainLoop(80);
    EXPECT_EQ(countLinesWith("release"), 0U);
    EXPECT_EQ(countLinesWith("cancel "), 1U);
    control->unblock("busy");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("cancel ") == 2; }, 3));
    EXPECT_EQ(countLinesWith("release"), 0U);

    // 3. Pointer/grab lost (GTK gesture cancel) -> cancel(g) runs, not release
    g_signal_emit_by_name(click, "pressed", 1, 20.0, 20.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("press") == 3; }, 3));
    g_signal_emit_by_name(click, "cancel", nullptr);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("cancel ") == 3; }, 3));
    EXPECT_EQ(countLinesWith("release"), 0U);

    // 4. Block removed during drag -> cancel(g) runs without crashing
    g_signal_emit_by_name(click, "pressed", 1, 20.0, 20.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("press") == 4; }, 3));
    run("drop");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("cancel ") == 4; }, 3));
    EXPECT_EQ(drawing(), nullptr);
}

TEST_F(PluginDrawingInput, releaseMayEditRemoveBlockRemovePanelAndCloseDocument) {
    // 1. release edits document, then removes its own block
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          press = function() end,
          release = function()
              local ok, err = xoj.document.edit('from release', function()
                  xoj.document.page(1):layer(1):insert{ kind = 'shape', shape = 'rectangle',
                                                        x = 10, y = 10, width = 30, height = 30 }
              end)
              report('edit ' .. tostring(ok) .. ' ' .. tostring(err))
              panel:setContent{}
          end }
    )LUA",
                 "", "permissions=files,edit\n");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    g_signal_emit_by_name(click, "pressed", 1, 10.0, 10.0);
    g_signal_emit_by_name(click, "released", 1, 10.0, 10.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return output().size() == 1 && drawing() == nullptr; }, 3));
    EXPECT_EQ(output()[0], "edit true nil");
}

TEST_F(PluginDrawingInput, releaseRemovesPanelAndReplacesDocumentSafely) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          press = function() end,
          release = function()
              report('removing')
              panel:remove()
          end }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    g_signal_emit_by_name(click, "pressed", 1, 10.0, 10.0);
    g_signal_emit_by_name(click, "released", 1, 10.0, 10.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return output().size() == 1 && drawing() == nullptr; }, 3));
    EXPECT_EQ(output()[0], "removing");
}

TEST_F(PluginDrawingInput, pressMoveHoverCancelAreReadOnly) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          press = function() tryEdit('press') end,
          move = function() tryEdit('move') end,
          hover = function() tryEdit('hover') end,
          cancel = function() tryEdit('cancel') end }
    )LUA",
                 R"LUA(
        local function tryEdit(where)
            local ok, err = pcall(function()
                xoj.document.edit('nope', function() end)
            end)
            report(where .. ' ' .. tostring(ok) .. ' ' .. tostring(err))
        end
    )LUA",
                 "permissions=files,edit\n");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    GtkEventController* motion = findController(w, GTK_TYPE_EVENT_CONTROLLER_MOTION);
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    GtkEventController* drag = findController(w, GTK_TYPE_GESTURE_DRAG);
    ASSERT_TRUE(motion && click && drag);

    g_signal_emit_by_name(motion, "motion", 15.0, 15.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("hover ") == 1; }, 3));
    g_signal_emit_by_name(click, "pressed", 1, 15.0, 15.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("press ") == 1; }, 3));
    g_signal_emit_by_name(drag, "drag-update", 10.0, 10.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("move ") == 1; }, 3));
    EXPECT_TRUE(keyDown(GDK_KEY_Escape));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("cancel ") == 1; }, 3));

    for (const auto& line: output()) {
        EXPECT_NE(line.find("false "), std::string::npos) << line;
    }
}

TEST_F(PluginDrawingInput, pluginDisabledDuringPressOrDragDoesNotCrashOrCallDisabledPlugin) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          press = function()
              report('disabling')
              xoj.plugin.disable()
          end,
          move = function() report('move-after-disable') end,
          release = function() report('release-after-disable') end,
          cancel = function() report('cancel-after-disable') end }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    GtkEventController* drag = findController(w, GTK_TYPE_GESTURE_DRAG);
    g_signal_emit_by_name(click, "pressed", 1, 15.0, 15.0);
    g_signal_emit_by_name(drag, "drag-update", 10.0, 10.0);
    g_signal_emit_by_name(click, "released", 1, 25.0, 25.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return drawing() == nullptr; }, 5));
    xoj::test::runMainLoop(150);
    EXPECT_EQ(output(), Lines{"disabling"});
}

TEST_F(PluginDrawingInput, failedPressGetsNoMoveOrReleaseAndReportsAfterPointerUp) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          press = function()
              if FAIL then
                  report('press-fail')
                  error('boom-press')
              end
              report('press-ok')
          end,
          move = function() report('move') end,
          release = function() report('release') end }
    )LUA",
                 "FAIL = true\n"
                 "xoj.commands.add{ id = 'fix', label = 'Fix', run = function() FAIL = false end }\n"
                 "xoj.commands.add{ id = 'break', label = 'Break', run = function() FAIL = true end }");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    GtkEventController* drag = findController(w, GTK_TYPE_GESTURE_DRAG);

    // Press fails while pointer is down: no dialog yet, no move, no release
    g_signal_emit_by_name(click, "pressed", 1, 15.0, 15.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("press-fail") == 1; }, 5));
    g_signal_emit_by_name(drag, "drag-update", 10.0, 10.0);
    settle();
    EXPECT_TRUE(messageDialogs().empty()) << "error must wait until pointer is up";
    EXPECT_EQ(countLinesWith("move"), 0U) << "failed press must get no move";

    // Release shows the error dialog once, and still does not call release
    g_signal_emit_by_name(click, "released", 1, 25.0, 25.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !messageDialogs().empty(); }, 5));
    EXPECT_EQ(countLinesWith("release"), 0U) << "failed press must get no release";
    destroyMessageDialogs();

    // Same error a second time is NOT shown again until a success happens in between
    g_signal_emit_by_name(click, "pressed", 1, 15.0, 15.0);
    g_signal_emit_by_name(click, "released", 1, 15.0, 15.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("press-fail") == 2; }, 5));
    settle();
    EXPECT_TRUE(messageDialogs().empty()) << "duplicate error must be suppressed until a success";

    // A success resets deduplication, so failing again reports again
    run("fix");
    g_signal_emit_by_name(click, "pressed", 1, 15.0, 15.0);
    g_signal_emit_by_name(click, "released", 1, 15.0, 15.0);
    ASSERT_TRUE(
            xoj::test::waitFor([&]() { return countLinesWith("press-ok") == 1 && countLinesWith("release") == 1; }, 5));
    run("break");
    g_signal_emit_by_name(click, "pressed", 1, 15.0, 15.0);
    g_signal_emit_by_name(click, "released", 1, 15.0, 15.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !messageDialogs().empty(); }, 5));
    destroyMessageDialogs();
}

TEST_F(PluginDrawingInput, endlessLoopInPressIsStoppedAt50ms) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          press = function() while true do pcall(function() while true do end end) end end,
          release = function() report('release') end }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    g_signal_emit_by_name(click, "pressed", 1, 10.0, 10.0);
    g_signal_emit_by_name(click, "released", 1, 10.0, 10.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !messageDialogs().empty(); }, 5));
    EXPECT_TRUE(output().empty());
    destroyMessageDialogs();
}

/// C++ painter that destroys its own window during a callback: verifies AliveFlag safety
TEST_F(PluginDrawingInput, areaDestroyedInsideCallbackDoesNotCrash) {
    struct SelfDestructPainter final: xoj::blocks::AreaPainter {
        GtkWidget** windowSlot = nullptr;
        int calls = 0;
        std::shared_ptr<std::atomic<size_t>> bytes = std::make_shared<std::atomic<size_t>>(0);
        std::optional<xoj::blocks::AreaDrawn> draw(const xoj::blocks::AreaLook&) const override {
            xoj::blocks::AreaDrawn d;
            d.words = "chart";
            return d;
        }
        bool has(xoj::blocks::AreaHandler h) const override {
            return h == xoj::blocks::AreaHandler::PRESS || h == xoj::blocks::AreaHandler::HOVER;
        }
        xoj::blocks::AreaCallResult call(xoj::blocks::AreaHandler, const xoj::blocks::AreaEvent&,
                                         const std::shared_ptr<const void>&,
                                         const xoj::blocks::AreaLook&) const override {
            const_cast<int&>(calls)++;
            if (windowSlot && *windowSlot) {
                GtkWidget* win = std::exchange(*windowSlot, nullptr);
                gtk_window_destroy(GTK_WINDOW(win));
            }
            return {};
        }
        std::shared_ptr<std::atomic<size_t>> textureBytes() const override { return bytes; }
        void note(const std::string&) const override {}
    };

    startDrawing("{kind = 'label', text = 'x'}");
    auto painter = std::make_shared<SelfDestructPainter>();
    auto state = std::make_shared<xoj::blocks::AreaState>();
    state->painter = painter;
    GtkWidget* areaWidget = xoj::blocks::newDrawingArea(state);
    GtkWidget* win = gtk_window_new();
    painter->windowSlot = &win;
    gtk_window_set_default_size(GTK_WINDOW(win), 200, 200);
    gtk_window_set_child(GTK_WINDOW(win), areaWidget);
    xoj::blocks::updateDrawingArea(areaWidget, "x", {100, std::nullopt}, "");
    gtk_window_present(GTK_WINDOW(win));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gtk_widget_get_mapped(areaWidget); }, 3));

    GtkEventController* click = findController(areaWidget, GTK_TYPE_GESTURE_CLICK);
    ASSERT_TRUE(click);
    g_signal_emit_by_name(click, "pressed", 1, 20.0, 20.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return win == nullptr; }, 3));
    EXPECT_EQ(painter->calls, 1);
}

/// Review #1(a): while the plugin is busy (!isFree()), the last move flushed before release must not be dropped
TEST_F(PluginDrawingInput, busyPluginPreservesFinalMoveBeforeRelease) {
    struct BusyPainter final: xoj::blocks::AreaPainter {
        mutable bool busy = false;
        mutable std::vector<std::function<void()>> waiting;
        mutable std::vector<std::string> log;
        std::shared_ptr<std::atomic<size_t>> bytes = std::make_shared<std::atomic<size_t>>(0);

        std::optional<xoj::blocks::AreaDrawn> draw(const xoj::blocks::AreaLook&) const override {
            xoj::blocks::AreaDrawn d;
            d.words = "chart";
            return d;
        }
        bool has(xoj::blocks::AreaHandler h) const override {
            return h == xoj::blocks::AreaHandler::PRESS || h == xoj::blocks::AreaHandler::MOVE ||
                   h == xoj::blocks::AreaHandler::RELEASE;
        }
        bool isFree() const override { return !busy; }
        bool whenFree(std::function<void()> fn) const override {
            if (!busy) {
                return false;
            }
            waiting.push_back(std::move(fn));
            return true;
        }
        void becomeFree() {
            busy = false;
            auto callbacks = std::move(waiting);
            waiting.clear();
            for (auto& cb: callbacks) {
                Util::execInUiThread(std::move(cb));
            }
        }
        xoj::blocks::AreaCallResult call(xoj::blocks::AreaHandler h, const xoj::blocks::AreaEvent& e,
                                         const std::shared_ptr<const void>&,
                                         const xoj::blocks::AreaLook&) const override {
            const char* name = h == xoj::blocks::AreaHandler::PRESS   ? "press" :
                               h == xoj::blocks::AreaHandler::MOVE    ? "move" :
                               h == xoj::blocks::AreaHandler::RELEASE ? "release" :
                                                                        "other";
            log.push_back(std::string(name) + " " + std::to_string(static_cast<int>(e.x)) + "," +
                          std::to_string(static_cast<int>(e.y)));
            return {};
        }
        std::shared_ptr<std::atomic<size_t>> textureBytes() const override { return bytes; }
        void note(const std::string&) const override {}
    };

    startDrawing("{kind = 'label', text = 'x'}");
    auto painter = std::make_shared<BusyPainter>();
    auto state = std::make_shared<xoj::blocks::AreaState>();
    state->painter = painter;
    GtkWidget* areaWidget = xoj::blocks::newDrawingArea(state);
    GtkWidget* win = gtk_window_new();
    gtk_window_set_default_size(GTK_WINDOW(win), 200, 200);
    gtk_window_set_child(GTK_WINDOW(win), areaWidget);
    xoj::blocks::updateDrawingArea(areaWidget, "x", {100, std::nullopt}, "");
    gtk_window_present(GTK_WINDOW(win));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gtk_widget_get_mapped(areaWidget); }, 3));

    GtkEventController* click = findController(areaWidget, GTK_TYPE_GESTURE_CLICK);
    GtkEventController* drag = findController(areaWidget, GTK_TYPE_GESTURE_DRAG);
    ASSERT_TRUE(click && drag);

    g_signal_emit_by_name(click, "pressed", 1, 10.0, 10.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return painter->log.size() == 1; }, 3));

    // Plugin becomes busy mid-drag; user moves and releases before plugin is free again
    painter->busy = true;
    g_signal_emit_by_name(drag, "drag-update", 15.0, 20.0);
    g_signal_emit_by_name(drag, "drag-update", 30.0, 40.0);
    g_signal_emit_by_name(click, "released", 1, 40.0, 50.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !painter->waiting.empty(); }, 3));
    EXPECT_EQ(painter->log, (std::vector<std::string>{"press 10,10"}));

    painter->becomeFree();
    ASSERT_TRUE(xoj::test::waitFor([&]() { return painter->log.size() == 3; }, 3))
            << "got " << painter->log.size() << " events";
    EXPECT_EQ(painter->log, (std::vector<std::string>{"press 10,10", "move 40,50", "release 40,50"}));
    gtk_window_destroy(GTK_WINDOW(win));
}

/// Review #1(b): a waiting release of drag 1 must run before the press of drag 2
TEST_F(PluginDrawingInput, waitingReleaseRunsBeforeNextDragPress) {
    struct BusyPainter final: xoj::blocks::AreaPainter {
        mutable bool busy = false;
        mutable std::vector<std::function<void()>> waiting;
        mutable std::vector<std::string> log;
        std::shared_ptr<std::atomic<size_t>> bytes = std::make_shared<std::atomic<size_t>>(0);

        std::optional<xoj::blocks::AreaDrawn> draw(const xoj::blocks::AreaLook&) const override {
            xoj::blocks::AreaDrawn d;
            d.words = "chart";
            return d;
        }
        bool has(xoj::blocks::AreaHandler h) const override {
            return h == xoj::blocks::AreaHandler::PRESS || h == xoj::blocks::AreaHandler::RELEASE;
        }
        bool isFree() const override { return !busy; }
        bool whenFree(std::function<void()> fn) const override {
            if (!busy) {
                return false;
            }
            waiting.push_back(std::move(fn));
            return true;
        }
        void becomeFreeAsync() {
            busy = false;
            auto callbacks = std::move(waiting);
            waiting.clear();
            for (auto& cb: callbacks) {
                Util::execInUiThread(std::move(cb));
            }
        }
        xoj::blocks::AreaCallResult call(xoj::blocks::AreaHandler h, const xoj::blocks::AreaEvent& e,
                                         const std::shared_ptr<const void>&,
                                         const xoj::blocks::AreaLook&) const override {
            const char* name = h == xoj::blocks::AreaHandler::PRESS ? "press" : "release";
            log.push_back(std::string(name) + " " + std::to_string(static_cast<int>(e.x)) + "," +
                          std::to_string(static_cast<int>(e.y)));
            return {};
        }
        std::shared_ptr<std::atomic<size_t>> textureBytes() const override { return bytes; }
        void note(const std::string&) const override {}
    };

    startDrawing("{kind = 'label', text = 'x'}");
    auto painter = std::make_shared<BusyPainter>();
    auto state = std::make_shared<xoj::blocks::AreaState>();
    state->painter = painter;
    GtkWidget* areaWidget = xoj::blocks::newDrawingArea(state);
    GtkWidget* win = gtk_window_new();
    gtk_window_set_default_size(GTK_WINDOW(win), 200, 200);
    gtk_window_set_child(GTK_WINDOW(win), areaWidget);
    xoj::blocks::updateDrawingArea(areaWidget, "x", {100, std::nullopt}, "");
    gtk_window_present(GTK_WINDOW(win));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gtk_widget_get_mapped(areaWidget); }, 3));

    GtkEventController* click = findController(areaWidget, GTK_TYPE_GESTURE_CLICK);
    ASSERT_TRUE(click);

    // Drag 1 press runs; plugin becomes busy; drag 1 release waits via whenFree
    g_signal_emit_by_name(click, "pressed", 1, 10.0, 10.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return painter->log.size() == 1; }, 3));
    painter->busy = true;
    g_signal_emit_by_name(click, "released", 1, 30.0, 30.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !painter->waiting.empty(); }, 3));

    // Plugin becomes free (posting whenFree at G_PRIORITY_DEFAULT_IDLE) and drag 2 starts right away
    painter->becomeFreeAsync();
    g_signal_emit_by_name(click, "pressed", 1, 60.0, 60.0);
    g_signal_emit_by_name(click, "released", 1, 70.0, 70.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return painter->log.size() == 4; }, 3));
    EXPECT_EQ(painter->log, (std::vector<std::string>{"press 10,10", "release 30,30", "press 60,60", "release 70,70"}));
    gtk_window_destroy(GTK_WINDOW(win));
}

/// Review #2: when draw() returns no picture, an overlay survives resize/poke and is cleared only on theme change
TEST_F(PluginDrawingInput, overlaySurvivesResizeWhenDrawReturnsEmptyAndClearsOnThemeChange) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100,
          draw = function() report('draw'); return {}, 'empty' end,
          press = function()
              return { { kind = 'shape', shape = 'rectangle', x = 10, y = 10, width = 20, height = 20, fill = 'blue' } }
          end }
    )LUA");
    theme(false);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return drawing() && countLinesWith("draw") >= 1; }, 5));
    GtkWidget* w = drawing();
    ASSERT_EQ(area::areaTexture(w), nullptr) << "base drawing must have no picture";

    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    ASSERT_TRUE(click);
    g_signal_emit_by_name(click, "pressed", 1, 20.0, 20.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return area::areaOverlayTexture(w) != nullptr; }, 3));

    // Resize and poke with the same theme: overlay must remain
    const size_t drawsBefore = countLinesWith("draw");
    gtk_widget_set_size_request(w, -1, 130);
    xoj::blocks::pokeDrawingArea(w);
    ASSERT_TRUE(xoj::test::waitFor(
            [&]() { return gtk_widget_get_height(w) == 130 && countLinesWith("draw") > drawsBefore; }, 3));
    EXPECT_NE(area::areaOverlayTexture(w), nullptr) << "overlay must survive resize/poke when draw returns no picture";

    // Theme change: overlay painted with old theme colors must be cleared
    theme(true);
    EXPECT_TRUE(xoj::test::waitFor([&]() { return area::areaOverlayTexture(w) == nullptr; }, 3))
            << "overlay must be cleared on theme change";
    g_signal_emit_by_name(click, "released", 1, 20.0, 20.0);
    settle();
}

/// Cancelling a drag whose press has not run yet or failed must still re-run hover when pointer is inside
TEST_F(PluginDrawingInput, cancelBeforePressOrAfterFailedPressRestoresHover) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          hover = function(e)
              report(('hover %.0f,%.0f'):format(e.x, e.y))
              return { { kind = 'shape', shape = 'rectangle', x = 5, y = 5, width = 10, height = 10, fill = 'blue' } }
          end,
          press = function()
              report('press-fail')
              error('boom')
          end }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    GtkEventController* motion = findController(w, GTK_TYPE_EVENT_CONTROLLER_MOTION);
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    ASSERT_TRUE(motion && click);

    // 1. Hover shows overlay
    g_signal_emit_by_name(motion, "motion", 30.0, 40.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("hover ") == 1 && area::areaOverlayTexture(w); }, 3));

    // 2. Press followed synchronously by Escape (before press runs): overlay was cleared on press, hover must come back
    g_signal_emit_by_name(click, "pressed", 1, 30.0, 40.0);
    EXPECT_EQ(area::areaOverlayTexture(w), nullptr);
    EXPECT_TRUE(keyDown(GDK_KEY_Escape));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("hover ") == 2 && area::areaOverlayTexture(w); }, 3))
            << "hover must re-run after cancelling a drag before press ran";

    // 3. Press runs and fails, then Escape cancels drag: hover must come back too
    g_signal_emit_by_name(click, "pressed", 1, 30.0, 40.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("press-fail") == 1; }, 3));
    EXPECT_TRUE(keyDown(GDK_KEY_Escape));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("hover ") == 3 && area::areaOverlayTexture(w); }, 3))
            << "hover must re-run after cancelling a drag whose press failed";
    destroyMessageDialogs();
}

/// HeldKeys tracks non-printable keys (arrows, F-keys) as well as Enter/space and letters
TEST_F(PluginDrawingInput, heldKeysTracksAllKeys) {
    startWindow();
    GtkWidget* win = gtk_window_new();
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_window_set_child(GTK_WINDOW(win), box);
    xoj::gui::HeldKeys::watch(box);
    gtk_window_present(GTK_WINDOW(win));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gtk_widget_get_mapped(box); }, 3));

    GtkEventController* heldCtrl = findController(win, GTK_TYPE_EVENT_CONTROLLER_KEY);
    ASSERT_TRUE(heldCtrl);
    gboolean handled = FALSE;
    // First press of Left (keycode 113) is not a repeat; second press before release is a repeat
    g_signal_emit_by_name(heldCtrl, "key-pressed", GDK_KEY_Left, 113U, GdkModifierType(0), &handled);
    EXPECT_FALSE(xoj::gui::HeldKeys::isRepeat(box, GDK_KEY_Left, 113U));
    g_signal_emit_by_name(heldCtrl, "key-pressed", GDK_KEY_Left, 113U, GdkModifierType(0), &handled);
    EXPECT_TRUE(xoj::gui::HeldKeys::isRepeat(box, GDK_KEY_Left, 113U));
    g_signal_emit_by_name(heldCtrl, "key-released", GDK_KEY_Left, 113U, GdkModifierType(0));
    EXPECT_FALSE(xoj::gui::HeldKeys::isRepeat(box, GDK_KEY_Left, 113U));

    // F5 and Shift-changed keyval on same hardware keycode are tracked too
    g_signal_emit_by_name(heldCtrl, "key-pressed", GDK_KEY_F5, 71U, GdkModifierType(0), &handled);
    EXPECT_FALSE(xoj::gui::HeldKeys::isRepeat(box, GDK_KEY_F5, 71U));
    g_signal_emit_by_name(heldCtrl, "key-pressed", GDK_KEY_F5, 71U, GdkModifierType(0), &handled);
    EXPECT_TRUE(xoj::gui::HeldKeys::isRepeat(box, GDK_KEY_F5, 71U));
    g_signal_emit_by_name(heldCtrl, "key-released", GDK_KEY_F5, 71U, GdkModifierType(0));

    g_signal_emit_by_name(heldCtrl, "key-pressed", GDK_KEY_a, 38U, GdkModifierType(0), &handled);
    g_signal_emit_by_name(heldCtrl, "key-pressed", GDK_KEY_A, 38U, GDK_SHIFT_MASK, &handled);
    EXPECT_TRUE(xoj::gui::HeldKeys::isRepeat(box, GDK_KEY_A, 38U));
    g_signal_emit_by_name(heldCtrl, "key-released", GDK_KEY_A, 38U, GDK_SHIFT_MASK);
    EXPECT_FALSE(xoj::gui::HeldKeys::isRepeat(box, GDK_KEY_a, 38U));

    EXPECT_TRUE(xoj::gui::HeldKeys::isPress(GDK_KEY_Return));
    EXPECT_TRUE(xoj::gui::HeldKeys::isPress(GDK_KEY_space));
    EXPECT_FALSE(xoj::gui::HeldKeys::isPress(GDK_KEY_Left));
    gtk_window_destroy(GTK_WINDOW(win));
}

TEST_F(PluginDrawingInput, keysFocusByClickAndPanelFocusAndCarrySizeAndNames) {
    startWith(R"LUA(
        local panel = xoj.panels.add{ id = 'p', label = 'P', icon = 'view-list-symbolic' }
        local function base(a)
            return { { kind = 'path', points = { 0, 0, a.width, a.height }, color = 'blue' } }, 'line'
        end
        panel:setContent{
            { kind = 'drawing', id = 'plain', label = 'Plain', height = 60, draw = base },
            { kind = 'drawing', id = 'k', label = 'Keys', height = 100, draw = base,
              key = function(e)
                  report(('key %s shift=%s rep=%s size=%dx%d'):format(
                      e.key, tostring(e.shift), tostring(e.repeated), e.width, e.height))
              end,
              keyUp = function(e)
                  report(('up %s shift=%s rep=%s size=%dx%d'):format(
                      e.key, tostring(e.shift), tostring(e.repeated), e.width, e.height))
              end },
            { kind = 'button', id = 'btn', label = 'Focus', run = function() panel:focus('k') end },
        }
    )LUA");
    ASSERT_TRUE(waitDrawn(1));
    GtkWidget* plain = drawing(0);
    GtkWidget* keyed = drawing(1);
    ASSERT_TRUE(plain && keyed);

    EXPECT_FALSE(gtk_widget_get_focusable(plain));
    EXPECT_TRUE(gtk_widget_get_focusable(keyed));
    EXPECT_TRUE(gtk_widget_has_css_class(keyed, "blocks-drawing"));

    // Focus by click (area has key without press)
    GtkEventController* click = findController(keyed, GTK_TYPE_GESTURE_CLICK);
    ASSERT_TRUE(click);
    g_signal_emit_by_name(click, "pressed", 1, 20.0, 20.0);
    EXPECT_EQ(gtk_window_get_focus(gtkWindow()), keyed);

    // Focus by panel:focus(id) from button run
    gtk_window_set_focus(gtkWindow(), nullptr);
    EXPECT_NE(gtk_window_get_focus(gtkWindow()), keyed);
    GtkWidget* btn = blockButton("Focus");
    ASSERT_TRUE(btn);
    gtk_widget_activate(btn);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gtk_window_get_focus(gtkWindow()) == keyed; }, 3));

    GtkEventController* keyCtrl = findController(keyed, GTK_TYPE_EVENT_CONTROLLER_KEY);
    ASSERT_TRUE(keyCtrl);
    const std::string sz = std::to_string(gtk_widget_get_width(keyed)) + "x100";
    auto sendPress = [&](guint kv, guint code, GdkModifierType mods) {
        gboolean handled = FALSE;
        g_signal_emit_by_name(keyCtrl, "key-pressed", kv, code, mods, &handled);
        return handled != FALSE;
    };
    auto sendRelease = [&](guint kv, guint code, GdkModifierType mods) {
        g_signal_emit_by_name(keyCtrl, "key-released", kv, code, mods);
    };

    // Lowercase letter with Shift, digit, plus, Left, space, Return, F5
    EXPECT_TRUE(sendPress(GDK_KEY_A, 38, GDK_SHIFT_MASK));
    EXPECT_TRUE(output().empty()) << "key callback must not run synchronously inside GTK event";
    sendRelease(GDK_KEY_A, 38, GDK_SHIFT_MASK);
    EXPECT_TRUE(sendPress(GDK_KEY_7, 16, GdkModifierType(0)));
    sendRelease(GDK_KEY_7, 16, GdkModifierType(0));
    EXPECT_TRUE(sendPress(GDK_KEY_plus, 21, GDK_SHIFT_MASK));
    sendRelease(GDK_KEY_plus, 21, GDK_SHIFT_MASK);
    EXPECT_TRUE(sendPress(GDK_KEY_Left, 113, GdkModifierType(0)));
    EXPECT_TRUE(sendPress(GDK_KEY_Left, 113, GdkModifierType(0)));  // repeat
    sendRelease(GDK_KEY_Left, 113, GdkModifierType(0));
    EXPECT_TRUE(sendPress(GDK_KEY_space, 65, GdkModifierType(0)));
    sendRelease(GDK_KEY_space, 65, GdkModifierType(0));
    EXPECT_TRUE(sendPress(GDK_KEY_Return, 36, GdkModifierType(0)));
    sendRelease(GDK_KEY_Return, 36, GdkModifierType(0));
    EXPECT_TRUE(sendPress(GDK_KEY_F5, 71, GdkModifierType(0)));
    sendRelease(GDK_KEY_F5, 71, GdkModifierType(0));

    ASSERT_TRUE(xoj::test::waitFor([&]() { return output().size() == 15; }, 5));
    EXPECT_EQ(output()[0], "key a shift=true rep=false size=" + sz);
    EXPECT_EQ(output()[1], "up a shift=true rep=false size=" + sz);
    EXPECT_EQ(output()[2], "key 7 shift=false rep=false size=" + sz);
    EXPECT_EQ(output()[4], "key plus shift=true rep=false size=" + sz);
    EXPECT_EQ(output()[6], "key Left shift=false rep=false size=" + sz);
    EXPECT_EQ(output()[7], "key Left shift=false rep=true size=" + sz);
    EXPECT_EQ(output()[8], "up Left shift=false rep=false size=" + sz);
    EXPECT_EQ(output()[9], "key space shift=false rep=false size=" + sz);
    EXPECT_EQ(output()[11], "key Return shift=false rep=false size=" + sz);
    EXPECT_EQ(output()[13], "key F5 shift=false rep=false size=" + sz);
}

TEST_F(PluginDrawingInput, keysPropagateTabEscapeModifiersAndEscapeCancelsDragFirst) {
    startWith(R"LUA(
        local panel = xoj.panels.add{ id = 'p', label = 'P', icon = 'view-list-symbolic' }
        local function base(a)
            return { { kind = 'path', points = { 0, 0, a.width, a.height }, color = 'blue' } }, 'line'
        end
        panel:setContent{
            { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
              press = function() report('press') end,
              cancel = function() report('cancel') end,
              key = function(e) report('key ' .. e.key) end },
            { kind = 'button', id = 'b', label = 'Run', key = 'b', run = function() report('button-b') end },
        }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    ASSERT_TRUE(gtk_widget_grab_focus(w));
    ASSERT_EQ(gtk_window_get_focus(gtkWindow()), w);

    GtkEventController* keyCtrl = findController(w, GTK_TYPE_EVENT_CONTROLLER_KEY);
    ASSERT_TRUE(keyCtrl);
    auto emitOnArea = [&](guint kv, GdkModifierType mods) {
        gboolean handled = FALSE;
        g_signal_emit_by_name(keyCtrl, "key-pressed", kv, 0U, mods, &handled);
        return handled != FALSE;
    };

    // Never taken: Tab, Shift+Tab, Escape, Ctrl/Alt/Super, bare modifiers
    EXPECT_FALSE(emitOnArea(GDK_KEY_Tab, GdkModifierType(0)));
    EXPECT_FALSE(emitOnArea(GDK_KEY_ISO_Left_Tab, GDK_SHIFT_MASK));
    EXPECT_FALSE(emitOnArea(GDK_KEY_Escape, GdkModifierType(0)));
    EXPECT_FALSE(emitOnArea(GDK_KEY_s, GDK_CONTROL_MASK));
    EXPECT_FALSE(emitOnArea(GDK_KEY_a, GDK_ALT_MASK));
    EXPECT_FALSE(emitOnArea(GDK_KEY_x, GDK_SUPER_MASK));
    EXPECT_FALSE(emitOnArea(GDK_KEY_Shift_L, GdkModifierType(0)));
    xoj::test::runMainLoop(80);
    EXPECT_TRUE(output().empty());

    // Bare key 'b' goes to the focused area, NOT the button with key = 'b'
    EXPECT_TRUE(keyDown(GDK_KEY_b));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return output().size() == 1; }, 3));
    EXPECT_EQ(output()[0], "key b");
    xoj::test::runMainLoop(80);
    EXPECT_EQ(countLinesWith("button-b"), 0U);

    // Escape during active drag cancels drag first and keeps focus in the area
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    ASSERT_TRUE(click);
    g_signal_emit_by_name(click, "pressed", 1, 20.0, 20.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("press") == 1; }, 3));
    EXPECT_TRUE(keyDown(GDK_KEY_Escape));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("cancel") == 1; }, 3));
    EXPECT_EQ(gtk_window_get_focus(gtkWindow()), w)
            << "first Escape during drag must cancel drag without leaving panel";

    // Second Escape (no drag active) leaves the panel back to the page
    EXPECT_TRUE(keyDown(GDK_KEY_Escape));
    EXPECT_NE(gtk_window_get_focus(gtkWindow()), w) << "Escape with no active drag must leave the panel";
}

TEST_F(PluginDrawingInput, keyUpFiresOnceOnFocusLossWindowInactiveBlockRemovedAndAppBlocked) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          key = function(e) report('key ' .. e.key) end,
          keyUp = function(e) report(('up %s %dx%d'):format(e.key, e.width, e.height)) end }
    )LUA",
                 "xoj.commands.add{ id = 'drop', label = 'Drop', run = function() panel:setContent{} end }");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    ASSERT_TRUE(gtk_widget_grab_focus(w));
    GtkEventController* keyCtrl = findController(w, GTK_TYPE_EVENT_CONTROLLER_KEY);
    GtkEventController* focusCtrl = findController(w, GTK_TYPE_EVENT_CONTROLLER_FOCUS);
    ASSERT_TRUE(keyCtrl && focusCtrl);

    auto pressKey = [&](guint kv, guint code) {
        gboolean handled = FALSE;
        g_signal_emit_by_name(keyCtrl, "key-pressed", kv, code, GdkModifierType(0), &handled);
        EXPECT_TRUE(handled);
    };

    // 1. Focus leave while 'a' is held fires keyUp once
    pressKey(GDK_KEY_a, 38);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("key a") == 1; }, 3));
    g_signal_emit_by_name(focusCtrl, "leave");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("up a ") == 1; }, 3));
    // Releasing afterwards must not fire a second keyUp
    g_signal_emit_by_name(keyCtrl, "key-released", GDK_KEY_a, 38U, GdkModifierType(0));
    xoj::test::runMainLoop(80);
    EXPECT_EQ(countLinesWith("up a "), 1U);

    // 2. Window deactivated while 'd' is held fires keyUp once
    ASSERT_TRUE(gtk_widget_grab_focus(w));
    g_signal_emit_by_name(focusCtrl, "enter");
    pressKey(GDK_KEY_d, 40);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("key d") == 1; }, 3));
    if (!gtk_window_is_active(gtkWindow())) {
        g_object_notify(G_OBJECT(gtkWindow()), "is-active");
        ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("up d ") == 1; }, 3));
    } else {
        g_signal_emit_by_name(focusCtrl, "leave");
        ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("up d ") == 1; }, 3));
    }

    // 3. App blocked while 'b' is held fires keyUp once unblocked
    ASSERT_TRUE(gtk_widget_grab_focus(w));
    pressKey(GDK_KEY_b, 56);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("key b") == 1; }, 3));
    control->block("busy");
    xoj::test::runMainLoop(80);
    EXPECT_EQ(countLinesWith("up b "), 0U) << "keyUp must wait while app is blocked";
    control->unblock("busy");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("up b ") == 1; }, 3));

    // 3. Block removed while 'c' is held fires keyUp once without crashing
    ASSERT_TRUE(gtk_widget_grab_focus(w));
    pressKey(GDK_KEY_c, 54);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("key c") == 1; }, 3));
    run("drop");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return drawing() == nullptr && countLinesWith("up c ") == 1; }, 3));
    xoj::test::runMainLoop(80);
    EXPECT_EQ(countLinesWith("up c "), 1U);
}

TEST_F(PluginDrawingInput, preFocusHeldKeyDoesNotArriveAsRepeated) {
    startWith(R"LUA(
        local panel = xoj.panels.add{ id = 'p', label = 'P', icon = 'view-list-symbolic' }
        local function base(a)
            return { { kind = 'path', points = { 0, 0, a.width, a.height }, color = 'blue' } }, 'line'
        end
        panel:setContent{
            { kind = 'drawing', id = 'board', label = 'Board', height = 100, draw = base,
              key = function(e) report(('key %s rep=%s'):format(e.key, tostring(e.repeated))) end,
              keyUp = function(e) report('up ' .. e.key) end },
            { kind = 'button', id = 'play', label = 'Play', run = function() panel:focus('board') end },
        }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    GtkWidget* play = blockButton("Play");
    ASSERT_TRUE(w && play);
    ASSERT_TRUE(gtk_widget_grab_focus(play));

    // Simulate Return pressed while Play has focus (HeldKeys on window records Return down)
    GtkEventController* heldCtrl = findController(GTK_WIDGET(gtkWindow()), GTK_TYPE_EVENT_CONTROLLER_KEY);
    ASSERT_TRUE(heldCtrl);
    gboolean handled = FALSE;
    g_signal_emit_by_name(heldCtrl, "key-pressed", GDK_KEY_Return, 36U, GdkModifierType(0), &handled);

    // Focus moves to the board while Return is still held
    gtk_widget_activate(play);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gtk_window_get_focus(gtkWindow()) == w; }, 3));

    // Return repeats while board has focus: HeldKeys marks it as repeated; board must ignore it
    g_signal_emit_by_name(heldCtrl, "key-pressed", GDK_KEY_Return, 36U, GdkModifierType(0), &handled);
    GtkEventController* areaKeyCtrl = findController(w, GTK_TYPE_EVENT_CONTROLLER_KEY);
    ASSERT_TRUE(areaKeyCtrl);
    g_signal_emit_by_name(areaKeyCtrl, "key-pressed", GDK_KEY_Return, 36U, GdkModifierType(0), &handled);
    g_signal_emit_by_name(heldCtrl, "key-released", GDK_KEY_Return, 36U, GdkModifierType(0));
    g_signal_emit_by_name(areaKeyCtrl, "key-released", GDK_KEY_Return, 36U, GdkModifierType(0));
    xoj::test::runMainLoop(80);
    EXPECT_TRUE(output().empty()) << "a key pressed before focus arrived must not fire key(repeated=true) or keyUp";

    // A fresh press after release arrives normally
    g_signal_emit_by_name(heldCtrl, "key-pressed", GDK_KEY_Return, 36U, GdkModifierType(0), &handled);
    g_signal_emit_by_name(areaKeyCtrl, "key-pressed", GDK_KEY_Return, 36U, GdkModifierType(0), &handled);
    g_signal_emit_by_name(heldCtrl, "key-released", GDK_KEY_Return, 36U, GdkModifierType(0));
    g_signal_emit_by_name(areaKeyCtrl, "key-released", GDK_KEY_Return, 36U, GdkModifierType(0));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return output().size() == 2; }, 3));
    EXPECT_EQ(output(), (Lines{"key Return rep=false", "up Return"}));
}

TEST_F(PluginDrawingInput, keysAndPointerShareOrderedQueueAndPermissions) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          press = function() report('press') end,
          release = function() report('release') end,
          key = function(e)
              local ok = pcall(xoj.document.edit, 'key-edit', function() end)
              report('key ' .. e.key .. ' edit=' .. tostring(ok))
          end,
          keyUp = function(e)
              local ok = pcall(xoj.document.edit, 'up-edit', function() end)
              report('up ' .. e.key .. ' edit=' .. tostring(ok))
          end }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    ASSERT_TRUE(gtk_widget_grab_focus(w));
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    GtkEventController* keyCtrl = findController(w, GTK_TYPE_EVENT_CONTROLLER_KEY);
    ASSERT_TRUE(click && keyCtrl);

    gboolean handled = FALSE;
    g_signal_emit_by_name(click, "pressed", 1, 15.0, 15.0);
    g_signal_emit_by_name(keyCtrl, "key-pressed", GDK_KEY_a, 38U, GdkModifierType(0), &handled);
    g_signal_emit_by_name(keyCtrl, "key-released", GDK_KEY_a, 38U, GdkModifierType(0));
    g_signal_emit_by_name(click, "released", 1, 20.0, 20.0);

    ASSERT_TRUE(xoj::test::waitFor([&]() { return output().size() == 4; }, 3));
    EXPECT_EQ(output(), (Lines{"press", "key a edit=true", "up a edit=false", "release"}));
}

TEST_F(PluginDrawingInput, tickCarriesDtAndSizeAndStopsWhenRemovedOrUnseen) {
    startWith(R"LUA(
        local panel = xoj.panels.add{ id = 'p', label = 'P', icon = 'view-list-symbolic' }
        local function base(a)
            return { { kind = 'path', points = { 0, 0, a.width, a.height }, color = 'blue' } }, 'line'
        end
        TICKS = 0
        MAX_DT = 0
        LAST_SIZE = ''
        local running = true
        local function show()
            panel:setContent{
                { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
                  tick = running and function(dt, a)
                      TICKS = TICKS + 1
                      if dt > MAX_DT then MAX_DT = dt end
                      LAST_SIZE = ('%dx%d'):format(a.width, a.height)
                  end or nil },
                { kind = 'label', text = ('pad\n'):rep(120) },
            }
        end
        xoj.commands.add{ id = 'stop', label = 'Stop', run = function() running = false show() end }
        xoj.commands.add{ id = 'start', label = 'Start', run = function() running = true show() end }
        show()
    )LUA");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    ASSERT_TRUE(w);

    auto readTicks = [this]() {
        Plugin* p = const_cast<Plugin*>(plugins().find("calltest"));
        lua_State* L = p->getLuaState();
        lua_getglobal(L, "TICKS");
        const int n = static_cast<int>(lua_tointeger(L, -1));
        lua_pop(L, 1);
        return n;
    };
    auto readMaxDt = [this]() {
        Plugin* p = const_cast<Plugin*>(plugins().find("calltest"));
        lua_State* L = p->getLuaState();
        lua_getglobal(L, "MAX_DT");
        const double v = lua_tonumber(L, -1);
        lua_pop(L, 1);
        return v;
    };
    auto readLastSize = [this]() {
        Plugin* p = const_cast<Plugin*>(plugins().find("calltest"));
        lua_State* L = p->getLuaState();
        lua_getglobal(L, "LAST_SIZE");
        const std::string s = lua_tostring(L, -1);
        lua_pop(L, 1);
        return s;
    };

    ASSERT_TRUE(xoj::test::waitFor([&]() { return readTicks() >= 3; }, 3));
    EXPECT_LE(readMaxDt(), 0.1 + 1e-6);
    EXPECT_EQ(readLastSize(), std::to_string(gtk_widget_get_width(w)) + "x100");

    // Scroll the area far out of sight: ticks must stop and produce 0 frames
    GtkWidget* scroller = gtk_widget_get_ancestor(w, GTK_TYPE_SCROLLED_WINDOW);
    ASSERT_TRUE(scroller);
    GtkAdjustment* vadj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroller));
    gtk_adjustment_set_value(vadj, gtk_adjustment_get_upper(vadj));
    settle();
    const int ticksOutOfSight = readTicks();
    g_object_set(gtk_settings_get_default(), "gtk-overlay-scrolling", FALSE, nullptr);
    GdkFrameClock* clock = gtk_widget_get_frame_clock(GTK_WIDGET(gtkWindow()));
    bool quietOutOfSight = false;
    for (int i = 0; i < 10 && !quietOutOfSight; ++i) {
        const gint64 before = gdk_frame_clock_get_frame_counter(clock);
        xoj::test::runMainLoop(200);
        quietOutOfSight = gdk_frame_clock_get_frame_counter(clock) == before;
    }
    EXPECT_TRUE(quietOutOfSight) << "ticking area scrolled out of sight must produce 0 frames";
    EXPECT_EQ(readTicks(), ticksOutOfSight);

    // Scroll back into sight: ticks resume with dt <= 0.1
    gtk_adjustment_set_value(vadj, 0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return readTicks() >= ticksOutOfSight + 3; }, 3));
    EXPECT_LE(readMaxDt(), 0.1 + 1e-6);

    // Removing tick via setContent stops ticks and produces 0 frames
    run("stop");
    const int ticksStopped = readTicks();
    bool quietStopped = false;
    for (int i = 0; i < 10 && !quietStopped; ++i) {
        const gint64 before = gdk_frame_clock_get_frame_counter(clock);
        xoj::test::runMainLoop(200);
        quietStopped = gdk_frame_clock_get_frame_counter(clock) == before;
    }
    EXPECT_TRUE(quietStopped) << "area without tick must produce 0 frames";
    EXPECT_EQ(readTicks(), ticksStopped);
    gtk_settings_reset_property(gtk_settings_get_default(), "gtk-overlay-scrolling");
}

TEST_F(PluginDrawingInput, tickStopsWhenAppBlockedAndResumesWithoutJump) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          tick = function(dt)
              TICKS = (TICKS or 0) + 1
              MAX_DT = math.max(MAX_DT or 0, dt)
          end }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    auto readTicks = [this]() {
        Plugin* p = const_cast<Plugin*>(plugins().find("calltest"));
        lua_State* L = p->getLuaState();
        lua_getglobal(L, "TICKS");
        const int n = static_cast<int>(lua_tointeger(L, -1));
        lua_pop(L, 1);
        return n;
    };
    ASSERT_TRUE(xoj::test::waitFor([&]() { return readTicks() >= 2; }, 3));

    control->block("busy");
    settle();
    const int frozen = readTicks();
    xoj::test::runMainLoop(200);
    EXPECT_EQ(readTicks(), frozen) << "tick must not run while app is blocked";

    control->unblock("busy");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return readTicks() >= frozen + 2; }, 3));
    Plugin* p = const_cast<Plugin*>(plugins().find("calltest"));
    lua_State* L = p->getLuaState();
    lua_getglobal(L, "MAX_DT");
    EXPECT_LE(lua_tonumber(L, -1), 0.1 + 1e-6);
    lua_pop(L, 1);
}

TEST_F(PluginDrawingInput, tickFailureAndDrawFailureStopTickUntilSetContent) {
    startWith(R"LUA(
        local panel = xoj.panels.add{ id = 'p', label = 'P', icon = 'view-list-symbolic' }
        local mode = 'fail-tick'
        local function show()
            panel:setContent{
                { kind = 'drawing', id = 'g', label = 'G', height = 100,
                  draw = function(a)
                      report('draw ' .. mode)
                      if mode == 'fail-draw' then error('draw-boom') end
                      return { { kind = 'path', points = { 0, 0, a.width, a.height }, color = 'blue' } }, 'line'
                  end,
                  tick = function()
                      report('tick ' .. mode)
                      if mode == 'fail-tick' then
                          error('tick-boom')
                      elseif mode == 'loop-tick' then
                          while true do end
                      elseif mode == 'fail-draw' then
                          panel:redraw('g')
                      end
                  end },
            }
        end
        xoj.commands.add{ id = 'redraw', label = 'Redraw', run = function() panel:redraw('g') end }
        xoj.commands.add{ id = 'loop', label = 'Loop', run = function() mode = 'loop-tick' show() end }
        xoj.commands.add{ id = 'faildraw', label = 'FailDraw', run = function() mode = 'fail-draw' show() end }
        xoj.commands.add{ id = 'ok', label = 'Ok', run = function() mode = 'ok' show() end }
        show()
    )LUA");
    // 1. Failing tick runs once, reports error, and stays off even after redraw
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("tick fail-tick") == 1 && !messageDialogs().empty(); },
                                   5));
    destroyMessageDialogs();
    run("redraw");
    xoj::test::runMainLoop(150);
    EXPECT_EQ(countLinesWith("tick fail-tick"), 1U) << "failed tick must stay off until setContent";

    // 2. Endless loop in tick is stopped at 50 ms and stays off
    run("loop");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("tick loop-tick") == 1 && !messageDialogs().empty(); },
                                   5));
    destroyMessageDialogs();
    xoj::test::runMainLoop(150);
    EXPECT_EQ(countLinesWith("tick loop-tick"), 1U);

    // 3. Failed draw stops tick too so tick calling redraw cannot loop a broken draw
    run("faildraw");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("draw fail-draw") == 1; }, 3));
    const size_t ticksAtDrawFail = countLinesWith("tick fail-draw");
    xoj::test::runMainLoop(150);
    EXPECT_EQ(countLinesWith("draw fail-draw"), 1U) << "failed draw must stop tick from re-triggering redraw";
    EXPECT_EQ(countLinesWith("tick fail-draw"), ticksAtDrawFail) << "tick must not run again after draw failed";

    // 4. setContent with working draw and tick resumes cleanly
    run("ok");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("tick ok") >= 2; }, 3));
}

TEST_F(PluginDrawingInput, areaClockSharesOneThirdBudgetInRoundRobin) {
    startWith(R"LUA(
        local panel = xoj.panels.add{ id = 'p', label = 'P', icon = 'view-list-symbolic' }
        local function base(a)
            return { { kind = 'path', points = { 0, 0, a.width, a.height }, color = 'blue' } }, 'line'
        end
        local function burn(ms)
            local stop = os.clock() + ms / 1000.0
            while os.clock() < stop do end
        end
        COUNT_A, COUNT_B = 0, 0
        ORDER = ''
        panel:setContent{
            { kind = 'drawing', id = 'a', label = 'A', height = 80, draw = base,
              tick = function()
                  COUNT_A = COUNT_A + 1
                  ORDER = ORDER .. 'A'
                  burn(15)
              end },
            { kind = 'drawing', id = 'b', label = 'B', height = 80, draw = base,
              tick = function()
                  COUNT_B = COUNT_B + 1
                  ORDER = ORDER .. 'B'
                  burn(15)
              end },
        }
    )LUA");
    ASSERT_TRUE(waitDrawn(1));

    const auto t0 = std::chrono::steady_clock::now();
    // Wait until both slow areas have run at least 4 times each
    auto readCounts = [this]() -> std::pair<int, int> {
        Plugin* p = const_cast<Plugin*>(plugins().find("calltest"));
        lua_State* L = p->getLuaState();
        lua_getglobal(L, "COUNT_A");
        const int a = static_cast<int>(lua_tointeger(L, -1));
        lua_pop(L, 1);
        lua_getglobal(L, "COUNT_B");
        const int b = static_cast<int>(lua_tointeger(L, -1));
        lua_pop(L, 1);
        return {a, b};
    };
    ASSERT_TRUE(xoj::test::waitFor(
            [&]() {
                const auto [a, b] = readCounts();
                return a >= 4 && b >= 4;
            },
            5));
    const double elapsedMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    const auto [a, b] = readCounts();

    // Round-robin fairness: neither area starves the other
    EXPECT_LE(std::abs(a - b), 2) << "counts A=" << a << " B=" << b;
    // Shared 1/3 budget: (a + b) * 15ms of work requires at least ~2x quiet time between calls
    // With 8+ calls of 15ms each (120ms+ work), elapsed wall time must be well above 2 * work (at least ~300ms)
    const double totalWorkMs = (a + b) * 15.0;
    EXPECT_GT(elapsedMs, totalWorkMs * 1.8)
            << "AreaClock must hold total work of all areas near 1/3 of wall time: work=" << totalWorkMs
            << "ms elapsed=" << elapsedMs << "ms (A=" << a << ", B=" << b << ")";
}

/// M2: a pen writing on the page makes whenFree() return false without the plugin stopping; drags, cancels, keyUp and
/// tick must resume after the pen lifts
TEST_F(PluginDrawingInput, penOnPageDoesNotDropDragCancelKeyUpOrTick) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          press = function(e, g) g.k = 1; report('press') end,
          move = function() report('move') end,
          release = function(e, g) report('release ' .. tostring(g.k)) end,
          cancel = function(g) report('cancel ' .. tostring(g.k)) end,
          key = function(e) report('key ' .. e.key) end,
          keyUp = function(e) report('up ' .. e.key) end,
          tick = function() TICKS = (TICKS or 0) + 1 end }
    )LUA",
                 "xoj.commands.add{ id = 'drop', label = 'Drop', run = function() panel:setContent{} end }");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    GtkEventController* drag = findController(w, GTK_TYPE_GESTURE_DRAG);
    GtkEventController* keyCtrl = findController(w, GTK_TYPE_EVENT_CONTROLLER_KEY);
    ASSERT_TRUE(click && drag && keyCtrl);

    auto readTicks = [this]() {
        Plugin* p = const_cast<Plugin*>(plugins().find("calltest"));
        lua_State* L = p->getLuaState();
        lua_getglobal(L, "TICKS");
        const int n = static_cast<int>(lua_tointeger(L, -1));
        lua_pop(L, 1);
        return n;
    };
    ASSERT_TRUE(xoj::test::waitFor([&]() { return readTicks() >= 2; }, 3));

    // 1. Pen down during a drag (and tick running): drag release and tick both resume once pen lifts
    g_signal_emit_by_name(click, "pressed", 1, 10.0, 10.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("press") == 1; }, 3));
    onPage(true);
    g_signal_emit_by_name(drag, "drag-update", 15.0, 10.0);
    g_signal_emit_by_name(click, "released", 1, 25.0, 20.0);
    xoj::test::runMainLoop(80);
    const int ticksWhilePenDown = readTicks();
    EXPECT_EQ(countLinesWith("release "), 0U) << "release must wait while pen is on the page";
    onPage(false);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("release 1") == 1; }, 3))
            << "release must arrive after pen leaves the page";
    ASSERT_TRUE(xoj::test::waitFor([&]() { return readTicks() >= ticksWhilePenDown + 2; }, 3))
            << "tick must resume after pen leaves the page";

    // 2. Pen down during block removal with held drag and held key: cancel and keyUp arrive after pen lifts
    ASSERT_TRUE(gtk_widget_grab_focus(w));
    g_signal_emit_by_name(click, "pressed", 1, 10.0, 10.0);
    gboolean handled = FALSE;
    g_signal_emit_by_name(keyCtrl, "key-pressed", GDK_KEY_a, 38U, GdkModifierType(0), &handled);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("press") == 2 && countLinesWith("key a") == 1; }, 3));
    control->getCommands().run("calltest.drop");
    onPage(true);
    xoj::test::runMainLoop(80);
    onPage(false);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("cancel 1") == 1 && countLinesWith("up a") == 1; }, 3))
            << "standalone cancel and keyUp must arrive after pen leaves the page";
}

/// M3 + S4: one painter per drag/key (the last with press/key) handles cancel/keyUp for both quick clicks and held
/// drags/keys when content drops press/key
TEST_F(PluginDrawingInput, quickClickAndContentChangesCancelWithLastPressPainter) {
    startWith(R"LUA(
        local panel = xoj.panels.add{ id = 'p', label = 'P', icon = 'view-list-symbolic' }
        local function base(a)
            return { { kind = 'path', points = { 0, 0, a.width, a.height }, color = 'blue' } }, 'line'
        end
        local function block(f)
            local b = { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base }
            for k, v in pairs(f) do b[k] = v end
            return b
        end
        local quickSpec = {
            press = function() report('q-press') panel:setContent{ block{} } end,
            release = function() report('q-release') end,
            cancel = function() report('q-cancel') end,
            key = function(e) report('qk-' .. e.key) panel:setContent{ block{} } end,
            keyUp = function(e) report('qu-' .. e.key) end,
        }
        xoj.commands.add{ id = 'quick', label = 'Q', run = function() panel:setContent{ block(quickSpec) } end }
        xoj.commands.add{ id = 'c1', label = 'C1', run = function()
            panel:setContent{ block{
                press = function() report('p1') end, cancel = function() report('c1') end,
                key = function() report('k1') end, keyUp = function() report('u1') end,
            } }
        end }
        xoj.commands.add{ id = 'c2', label = 'C2', run = function()
            panel:setContent{ block{
                press = function() report('p2') end, cancel = function() report('c2') end,
                key = function() report('k2') end, keyUp = function() report('u2') end,
            } }
        end }
        xoj.commands.add{ id = 'empty', label = 'E', run = function() panel:setContent{ block{} } end }
        panel:setContent{ block(quickSpec) }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();

    // 1. M3 quick click: press and release arrive before setContent{} updates the widget
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    ASSERT_TRUE(click);
    g_signal_emit_by_name(click, "pressed", 1, 10.0, 10.0);
    g_signal_emit_by_name(click, "released", 1, 10.0, 10.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("q-cancel") == 1; }, 3))
            << "quick click whose press removed press must call cancel";
    EXPECT_EQ(countLinesWith("q-release"), 0U);

    // 2. M3 quick key tap: key and keyUp arrive before setContent{} removes key
    run("quick");
    ASSERT_TRUE(gtk_widget_grab_focus(w));
    GtkEventController* keyCtrl = findController(w, GTK_TYPE_EVENT_CONTROLLER_KEY);
    ASSERT_TRUE(keyCtrl);
    gboolean handled = FALSE;
    g_signal_emit_by_name(keyCtrl, "key-pressed", GDK_KEY_a, 38U, GdkModifierType(0), &handled);
    g_signal_emit_by_name(keyCtrl, "key-released", GDK_KEY_a, 38U, GdkModifierType(0));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("qu-a") == 1; }, 3))
            << "quick key tap whose key removed key must call keyUp";

    // 3. S4 held drag & held key across content 1 -> content 2 -> content without press/key: content 2's cancel/keyUp
    run("c1");
    ASSERT_TRUE(gtk_widget_grab_focus(w));
    click = findController(w, GTK_TYPE_GESTURE_CLICK);
    keyCtrl = findController(w, GTK_TYPE_EVENT_CONTROLLER_KEY);
    ASSERT_TRUE(click && keyCtrl);
    g_signal_emit_by_name(click, "pressed", 1, 10.0, 10.0);
    g_signal_emit_by_name(keyCtrl, "key-pressed", GDK_KEY_b, 56U, GdkModifierType(0), &handled);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("p1") == 1 && countLinesWith("k1") == 1; }, 3));
    run("c2");
    run("empty");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("c2") == 1 && countLinesWith("u2") == 1; }, 3))
            << "cancel and keyUp must come from the last content that still had press/key (c2/u2, not c1/u1)";
    EXPECT_EQ(countLinesWith("c1"), 0U);
    EXPECT_EQ(countLinesWith("u1"), 0U);
}

/// K1: repeats of a held key coalesce to at most one waiting repeat while the plugin is busy
TEST_F(PluginDrawingInput, keyRepeatsCoalesceWhilePluginBusy) {
    struct BusyKeyPainter final: xoj::blocks::AreaPainter {
        bool free = true;
        std::vector<std::function<void()>> freeWaiters;
        std::vector<std::string> log;
        std::shared_ptr<std::atomic<size_t>> bytes = std::make_shared<std::atomic<size_t>>(0);

        std::optional<xoj::blocks::AreaDrawn> draw(const xoj::blocks::AreaLook&) const override {
            xoj::blocks::AreaDrawn d;
            d.words = "chart";
            return d;
        }
        bool has(xoj::blocks::AreaHandler h) const override {
            return h == xoj::blocks::AreaHandler::KEY || h == xoj::blocks::AreaHandler::KEY_UP;
        }
        bool isFree() const override { return free; }
        bool whenFree(std::function<void()> fn) const override {
            if (free) {
                return false;
            }
            const_cast<BusyKeyPainter*>(this)->freeWaiters.push_back(std::move(fn));
            return true;
        }
        xoj::blocks::AreaCallResult call(xoj::blocks::AreaHandler h, const xoj::blocks::AreaEvent& e,
                                         const std::shared_ptr<const void>&,
                                         const xoj::blocks::AreaLook&) const override {
            auto* self = const_cast<BusyKeyPainter*>(this);
            if (h == xoj::blocks::AreaHandler::KEY) {
                self->log.push_back(e.repeated ? ("rep " + e.key) : ("key " + e.key));
                if (!e.repeated) {
                    self->free = false;
                }
            } else if (h == xoj::blocks::AreaHandler::KEY_UP) {
                self->log.push_back("up " + e.key);
            }
            return {};
        }
        void becomeFree() {
            free = true;
            auto list = std::move(freeWaiters);
            freeWaiters.clear();
            for (auto& fn: list) {
                fn();
            }
        }
        std::shared_ptr<std::atomic<size_t>> textureBytes() const override { return bytes; }
        void note(const std::string&) const override {}
    };

    startWindow();
    auto painter = std::make_shared<BusyKeyPainter>();
    auto state = std::make_shared<xoj::blocks::AreaState>();
    state->painter = painter;
    GtkWidget* areaWidget = xoj::blocks::newDrawingArea(state);
    GtkWidget* win = gtk_window_new();
    gtk_window_set_default_size(GTK_WINDOW(win), 200, 200);
    gtk_window_set_child(GTK_WINDOW(win), areaWidget);
    xoj::blocks::updateDrawingArea(areaWidget, "x", {100, std::nullopt}, "");
    gtk_window_present(GTK_WINDOW(win));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gtk_widget_get_mapped(areaWidget); }, 3));

    GtkEventController* keyCtrl = findController(areaWidget, GTK_TYPE_EVENT_CONTROLLER_KEY);
    ASSERT_TRUE(keyCtrl);
    gboolean handled = FALSE;
    g_signal_emit_by_name(keyCtrl, "key-pressed", GDK_KEY_a, 38U, GdkModifierType(0), &handled);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return painter->log.size() == 1; }, 3));
    ASSERT_FALSE(painter->free);

    // 10 repeats arrive while busy: must coalesce to 1 waiting repeat
    for (int i = 0; i < 10; ++i) {
        g_signal_emit_by_name(keyCtrl, "key-pressed", GDK_KEY_a, 38U, GdkModifierType(0), &handled);
    }
    g_signal_emit_by_name(keyCtrl, "key-released", GDK_KEY_a, 38U, GdkModifierType(0));
    painter->becomeFree();
    ASSERT_TRUE(xoj::test::waitFor([&]() { return painter->log.size() >= 3; }, 3));
    xoj::test::runMainLoop(80);
    EXPECT_EQ(painter->log, (std::vector<std::string>{"key a", "rep a", "up a"}));
    gtk_window_destroy(GTK_WINDOW(win));
}

/// K2: AreaClock deduplicates quiet waiters per area
TEST_F(PluginDrawingInput, areaClockDeduplicatesQuietWaitersPerArea) {
    startWindow();
    GtkWidget* win = gtk_window_new();
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_window_set_child(GTK_WINDOW(win), box);
    gtk_window_present(GTK_WINDOW(win));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gtk_widget_get_mapped(box); }, 3));

    xoj::blocks::AreaClock::recordWork(box, std::chrono::milliseconds(20));
    int wakes = 0;
    for (int i = 0; i < 10; ++i) {
        EXPECT_TRUE(xoj::blocks::AreaClock::deferIfQuiet(box, box, [&wakes]() { return ++wakes > 0; }));
    }
    ASSERT_TRUE(xoj::test::waitFor([&]() { return wakes >= 1; }, 3));
    xoj::test::runMainLoop(80);
    EXPECT_EQ(wakes, 1) << "multiple pokes of one area during cooldown must wake it once";
    gtk_window_destroy(GTK_WINDOW(win));
}

/// C1 + C2: error after panel:remove() is still reported, and error suppression is remembered per handler
TEST_F(PluginDrawingInput, errorAfterPanelRemoveIsShownAndErrorsAreTrackedPerHandler) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          hover = function() report('hover'); error('hover-boom') end,
          press = function() report('press') end,
          release = function() report('release'); panel:remove(); error('release-boom') end }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    GtkEventController* motion = findController(w, GTK_TYPE_EVENT_CONTROLLER_MOTION);
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    ASSERT_TRUE(motion && click);

    // C2: hover fails -> 1 dialog; press succeeds -> hover fails again with same error -> still suppressed
    g_signal_emit_by_name(motion, "motion", 10.0, 10.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !messageDialogs().empty(); }, 3));
    destroyMessageDialogs();
    g_signal_emit_by_name(click, "pressed", 1, 10.0, 10.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("press") == 1; }, 3));
    g_signal_emit_by_name(click, "cancel", nullptr);
    settle();
    g_signal_emit_by_name(motion, "motion", 20.0, 20.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("hover") == 2; }, 3));
    xoj::test::runMainLoop(80);
    EXPECT_TRUE(messageDialogs().empty()) << "a success in press must not clear hover's remembered error";

    // C1: release removes its own panel and throws -> error dialog must still be shown
    g_signal_emit_by_name(click, "pressed", 1, 10.0, 10.0);
    g_signal_emit_by_name(click, "released", 1, 10.0, 10.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return drawing() == nullptr && !messageDialogs().empty(); }, 3))
            << "error in release after panel:remove() must still be reported";
    destroyMessageDialogs();
}

/// S1 + S2 + S3(fault 4): heavy overlay or overlay without memory room is dropped and logged once
TEST_F(PluginDrawingInput, overlayLogsOnceWhenTooHeavyOrNoRoom) {
    struct OverlayNotePainter final: xoj::blocks::AreaPainter {
        std::shared_ptr<const Drawing> nextOverlay;
        std::vector<std::string> notes;
        std::shared_ptr<std::atomic<size_t>> bytes = std::make_shared<std::atomic<size_t>>(0);

        std::optional<xoj::blocks::AreaDrawn> draw(const xoj::blocks::AreaLook&) const override {
            xoj::blocks::AreaDrawn d;
            d.words = "chart";
            return d;
        }
        bool has(xoj::blocks::AreaHandler h) const override { return h == xoj::blocks::AreaHandler::HOVER; }
        xoj::blocks::AreaCallResult call(xoj::blocks::AreaHandler, const xoj::blocks::AreaEvent&,
                                         const std::shared_ptr<const void>&,
                                         const xoj::blocks::AreaLook&) const override {
            xoj::blocks::AreaCallResult r;
            r.overlay = nextOverlay;
            return r;
        }
        std::shared_ptr<std::atomic<size_t>> textureBytes() const override { return bytes; }
        void note(const std::string& msg) const override {
            const_cast<OverlayNotePainter*>(this)->notes.push_back(msg);
        }
    };

    auto makeDrawing = [](std::vector<DrawingItem> items) {
        Drawing::Problem prob;
        auto d = Drawing::make(std::move(items), prob, Drawing::PREVIEW_LIMITS);
        EXPECT_TRUE(d) << prob.what;
        return d;
    };
    DrawingItem smallRect;
    smallRect.type = DrawingItem::Type::Path;
    smallRect.path = {PathStep::move(0, 0), PathStep::line(100, 0), PathStep::line(100, 80), PathStep::line(0, 80),
                      PathStep::close()};
    smallRect.fill = Color(0xff0000U);
    smallRect.fill->alpha = 255;
    const auto lightOverlay = makeDrawing({smallRect});

    DrawingItem heavyFill;
    heavyFill.type = DrawingItem::Type::Path;
    for (int i = 0; i < 3990; ++i) {
        const double x = static_cast<double>((i * 7919) % 180);
        const double y = static_cast<double>((i * 104729) % 100);
        heavyFill.path.push_back(i == 0 ? PathStep::move(x, y) : PathStep::line(x, y));
    }
    heavyFill.fill = Color(0xff0000U);
    heavyFill.fill->alpha = 255;
    const auto heavyOverlay = makeDrawing({heavyFill});

    startWindow();
    auto painter = std::make_shared<OverlayNotePainter>();
    auto state = std::make_shared<xoj::blocks::AreaState>();
    state->painter = painter;
    GtkWidget* areaWidget = xoj::blocks::newDrawingArea(state);
    GtkWidget* win = gtk_window_new();
    gtk_window_set_default_size(GTK_WINDOW(win), 200, 120);
    gtk_window_set_child(GTK_WINDOW(win), areaWidget);
    xoj::blocks::updateDrawingArea(areaWidget, "Chart", {100, std::nullopt}, "");
    gtk_window_present(GTK_WINDOW(win));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gtk_widget_get_mapped(areaWidget); }, 3));

    GtkEventController* motion = findController(areaWidget, GTK_TYPE_EVENT_CONTROLLER_MOTION);
    ASSERT_TRUE(motion);

    // 1. S2 + S1: heavy filled overlay is refused and logged once across repeated hover motions
    painter->nextOverlay = heavyOverlay;
    g_signal_emit_by_name(motion, "motion", 10.0, 10.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !painter->notes.empty(); }, 2))
            << "refused heavy overlay must log a note once";
    EXPECT_EQ(area::areaOverlayTexture(areaWidget), nullptr);
    g_signal_emit_by_name(motion, "motion", 20.0, 10.0);
    xoj::test::runMainLoop(60);
    EXPECT_EQ(painter->notes.size(), 1U) << "same overlay problem must only be logged once";

    // 2. S1 + S3(fault 4): light overlay without room in maxTextureBytes is dropped and logged once
    painter->notes.clear();
    painter->nextOverlay = lightOverlay;
    area::setMaxTextureBytes(1000);
    g_signal_emit_by_name(motion, "motion", 30.0, 10.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !painter->notes.empty(); }, 2))
            << "overlay without memory room must log a note once";
    EXPECT_EQ(area::areaOverlayTexture(areaWidget), nullptr);
    g_signal_emit_by_name(motion, "motion", 40.0, 10.0);
    xoj::test::runMainLoop(60);
    EXPECT_EQ(painter->notes.size(), 1U);

    // 3. Restoring room lets the light overlay paint cleanly
    area::setMaxTextureBytes(xoj::blocks::MAX_TEXTURE_BYTES);
    g_signal_emit_by_name(motion, "motion", 50.0, 10.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return area::areaOverlayTexture(areaWidget) != nullptr; }, 3));
    gtk_window_destroy(GTK_WINDOW(win));
}

/// S3 (fault 1): window losing active status cancels an active drag
TEST_F(PluginDrawingInput, windowLosingFocusCancelsActiveDrag) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          press = function() report('press') end,
          cancel = function() report('cancel') end }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    ASSERT_TRUE(click);
    g_signal_emit_by_name(click, "pressed", 1, 20.0, 20.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("press") == 1; }, 3));

    GtkWidget* other = gtk_window_new();
    gtk_window_set_default_size(GTK_WINDOW(other), 120, 120);
    gtk_window_present(GTK_WINDOW(other));
    xoj::test::waitFor([&]() { return !gtk_window_is_active(gtkWindow()); }, 1);
    if (!gtk_window_is_active(gtkWindow()) && countLinesWith("cancel") == 0) {
        g_object_notify(G_OBJECT(gtkWindow()), "is-active");
    }
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("cancel") == 1; }, 3))
            << "deactivating the window must cancel an active drag";
    gtk_window_destroy(GTK_WINDOW(other));
}

/// S3 (fault 2): Escape before press has run drops press cleanly without calling press or cancel
TEST_F(PluginDrawingInput, escapeBeforePressRunsDropsPressWithoutCancel) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          press = function() report('press') end,
          cancel = function() report('cancel') end }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    ASSERT_TRUE(click);

    // Same turn of the main loop: Escape arrives while press is still queued
    g_signal_emit_by_name(click, "pressed", 1, 20.0, 20.0);
    EXPECT_TRUE(keyDown(GDK_KEY_Escape));
    xoj::test::runMainLoop(80);
    EXPECT_EQ(countLinesWith("press"), 0U) << "queued press must be dropped by Escape before it runs";
    EXPECT_EQ(countLinesWith("cancel"), 0U);
}

/// S3 (fault 3): multiple Ctrl+wheel steps in one frame multiply their zoom factors
TEST_F(PluginDrawingInput, wheelStepsInOneFrameMultiplyFactor) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          zoom = function(e) report(('zoom %.4f'):format(e.factor)) end }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    EXPECT_TRUE(area::areaWheel(w, -1.0, true, 40.0, 40.0));
    EXPECT_TRUE(area::areaWheel(w, -1.0, true, 45.0, 45.0));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("zoom ") == 1; }, 3));
    EXPECT_EQ(output().back(), "zoom 1.5625");
}

/// S3 (faults 5 and 6): frame-bundled move while busy is queued before release, and removed block cancels after busy
TEST_F(PluginDrawingInput, busyFrameMoveAndRemovedBlockCancelArePreserved) {
    struct BusyDragPainter final: xoj::blocks::AreaPainter {
        bool free = true;
        std::vector<std::function<void()>> waiters;
        std::vector<std::string> log;
        std::shared_ptr<std::atomic<size_t>> bytes = std::make_shared<std::atomic<size_t>>(0);

        std::optional<xoj::blocks::AreaDrawn> draw(const xoj::blocks::AreaLook&) const override {
            xoj::blocks::AreaDrawn d;
            d.words = "box";
            return d;
        }
        bool has(xoj::blocks::AreaHandler h) const override {
            return h == xoj::blocks::AreaHandler::PRESS || h == xoj::blocks::AreaHandler::MOVE ||
                   h == xoj::blocks::AreaHandler::RELEASE || h == xoj::blocks::AreaHandler::CANCEL;
        }
        bool isFree() const override { return free; }
        bool whenFree(std::function<void()> fn) const override {
            if (free) {
                return false;
            }
            const_cast<BusyDragPainter*>(this)->waiters.push_back(std::move(fn));
            return true;
        }
        std::shared_ptr<const void> makeDrag() const override { return std::make_shared<int>(1); }
        xoj::blocks::AreaCallResult call(xoj::blocks::AreaHandler h, const xoj::blocks::AreaEvent& e,
                                         const std::shared_ptr<const void>&,
                                         const xoj::blocks::AreaLook&) const override {
            auto* self = const_cast<BusyDragPainter*>(this);
            if (h == xoj::blocks::AreaHandler::PRESS) {
                self->log.push_back("press");
                self->free = false;
            } else if (h == xoj::blocks::AreaHandler::MOVE) {
                self->log.push_back("move " + std::to_string(static_cast<int>(e.x)));
            } else if (h == xoj::blocks::AreaHandler::RELEASE) {
                self->log.push_back("release " + std::to_string(static_cast<int>(e.x)));
            } else if (h == xoj::blocks::AreaHandler::CANCEL) {
                self->log.push_back("cancel");
            }
            return {};
        }
        void becomeFree() {
            free = true;
            auto list = std::exchange(waiters, {});
            for (auto& fn: list) {
                fn();
            }
        }
        std::shared_ptr<std::atomic<size_t>> textureBytes() const override { return bytes; }
        void note(const std::string&) const override {}
    };

    startWindow();
    auto painter = std::make_shared<BusyDragPainter>();
    auto state = std::make_shared<xoj::blocks::AreaState>();
    state->painter = painter;
    GtkWidget* areaWidget = xoj::blocks::newDrawingArea(state);
    GtkWidget* win = gtk_window_new();
    gtk_window_set_default_size(GTK_WINDOW(win), 200, 120);
    gtk_window_set_child(GTK_WINDOW(win), areaWidget);
    xoj::blocks::updateDrawingArea(areaWidget, "G", {100, std::nullopt}, "");
    gtk_window_present(GTK_WINDOW(win));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gtk_widget_get_mapped(areaWidget); }, 3));

    GtkEventController* click = findController(areaWidget, GTK_TYPE_GESTURE_CLICK);
    GtkEventController* drag = findController(areaWidget, GTK_TYPE_GESTURE_DRAG);
    ASSERT_TRUE(click && drag);

    // Fault 5: let a frame tick run between drag-update and release while busy
    g_signal_emit_by_name(click, "pressed", 1, 10.0, 10.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return painter->log.size() == 1; }, 3));
    ASSERT_FALSE(painter->free);
    g_signal_emit_by_name(drag, "drag-update", 40.0, 20.0);
    xoj::test::runMainLoop(80);  // frame tick flushes pendingMove into queue while busy
    g_signal_emit_by_name(click, "released", 1, 70.0, 30.0);
    painter->becomeFree();
    ASSERT_TRUE(xoj::test::waitFor([&]() { return painter->log.size() >= 3; }, 3));
    EXPECT_EQ(painter->log, (std::vector<std::string>{"press", "move 50", "release 70"}));

    // Fault 6: block destroyed while plugin is busy must deliver standalone cancel once free
    painter->log.clear();
    g_signal_emit_by_name(click, "pressed", 1, 10.0, 10.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return painter->log.size() == 1; }, 3));
    ASSERT_FALSE(painter->free);
    gtk_window_destroy(GTK_WINDOW(win));
    xoj::test::runMainLoop(40);
    painter->becomeFree();
    ASSERT_TRUE(xoj::test::waitFor([&]() { return painter->log.size() >= 2; }, 3))
            << "cancel of a removed block must still run after the plugin becomes free";
    EXPECT_EQ(painter->log, (std::vector<std::string>{"press", "cancel"}));
}

/// S3 (fault 8): error from press is still shown when the drag ends with cancel instead of release
TEST_F(PluginDrawingInput, failedPressFollowedByCancelShowsError) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          press = function() report('press-fail') error('press-boom') end,
          cancel = function() report('cancel') end }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    ASSERT_TRUE(click);
    g_signal_emit_by_name(click, "pressed", 1, 20.0, 20.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("press-fail") == 1; }, 3));
    EXPECT_TRUE(messageDialogs().empty()) << "error stays deferred while pointer is down";
    EXPECT_TRUE(keyDown(GDK_KEY_Escape));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !messageDialogs().empty(); }, 3))
            << "cancelling a drag whose press failed must show the deferred error";
    destroyMessageDialogs();
}

/// S3 (fault 9): closing the sidebar during a drag cancels the drag and clears the overlay
TEST_F(PluginDrawingInput, closingSidebarDuringDragCancelsAndClearsOverlay) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          press = function()
              report('press')
              return { { kind = 'shape', shape = 'rectangle', x = 5, y = 5, width = 20, height = 20, fill = 'red' } }
          end,
          cancel = function() report('cancel') end }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    GtkEventController* click = findController(w, GTK_TYPE_GESTURE_CLICK);
    ASSERT_TRUE(click);
    g_signal_emit_by_name(click, "pressed", 1, 20.0, 20.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("press") == 1 && area::areaOverlayTexture(w); }, 3));

    control->setShowSidebar(false);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("cancel") == 1; }, 3))
            << "hiding the sidebar during a drag must cancel the drag";
    EXPECT_EQ(area::areaOverlayTexture(w), nullptr);
    control->setShowSidebar(true);
}

/// Before libadwaita 1.6 a hidden sidebar stays mapped, and nothing else tells the area that nobody sees it
TEST_F(PluginDrawingInput, hiddenSidebarStopsTickAndReleasesKeys) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
          key = function(e) report('key ' .. e.key) end,
          keyUp = function(e) report('keyUp ' .. e.key) end,
          tick = function() report('tick') end }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    gtk_widget_grab_focus(drawing());
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("tick") > 3; }, 3));
    EXPECT_TRUE(keyDown(GDK_KEY_b));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("key b") == 1; }, 3));

    control->setShowSidebar(false);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("keyUp b") == 1; }, 3));
    EXPECT_TRUE(xoj::test::waitFor(
            [&]() {
                const size_t before = countLinesWith("tick");
                xoj::test::runMainLoop(200);
                return countLinesWith("tick") == before;
            },
            5))
            << "nobody sees the area, and it goes on";

    const size_t hidden = countLinesWith("tick");
    control->setShowSidebar(true);
    EXPECT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("tick") > hidden + 3; }, 3));
}

/// S3 (fault 12): xoj.textSize outside an input callback does not keep the drawing area's font
TEST_F(PluginDrawingInput, textSizeDoesNotKeepAreaFontAfterInputCallback) {
    GtkSettings* settings = gtk_settings_get_default();
    int dpiBefore = 0;
    g_object_get(settings, "gtk-xft-dpi", &dpiBefore, nullptr);
    g_object_set(settings, "gtk-xft-dpi", 192 * 1024, nullptr);
    startWith(R"LUA(
        local function measure()
            local w, h = xoj.textSize('Wide words')
            return ('%.2f %.2f'):format(w, h)
        end
        local before = measure()
        local panel = xoj.panels.add{ id = 'p', label = 'P', icon = 'view-list-symbolic' }
        local function base() return {}, 'empty' end
        panel:setContent{
            { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base,
              hover = function() report('hover ' .. tostring(measure() ~= before)) end }
        }
        xoj.commands.add{ id = 'check', label = 'C', run = function()
            report('after ' .. tostring(measure() == before))
        end }
    )LUA");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return drawing() != nullptr; }, 5));
    GtkWidget* w = drawing();
    GtkEventController* motion = findController(w, GTK_TYPE_EVENT_CONTROLLER_MOTION);
    ASSERT_TRUE(motion);
    g_signal_emit_by_name(motion, "motion", 15.0, 15.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("hover ") == 1; }, 3));
    EXPECT_EQ(output().back(), "hover true") << "drawing area font must differ from document font for this test";
    run("check");
    EXPECT_EQ(output().back(), "after true") << "xoj.textSize after hover must restore the document font";
    g_object_set(settings, "gtk-xft-dpi", dpiBefore, nullptr);
}

/// S3 (fault 14): overlay on an area scrolled out of sight is freed from memory after keepUnseen expires
TEST_F(PluginDrawingInput, unseenOverlayIsFreedFromMemory) {
    area::setKeepUnseen(std::chrono::milliseconds(50));
    startWith(R"LUA(
        local panel = xoj.panels.add{ id = 'p', label = 'P', icon = 'view-list-symbolic' }
        panel:setContent{
            { kind = 'drawing', id = 'g', label = 'G', height = 100,
              draw = function() return {}, 'empty' end,
              hover = function()
                  return { { kind = 'shape', shape = 'rectangle', x = 0, y = 0, width = 80, height = 60, fill = 'red' } }
              end },
            { kind = 'label', text = ('line\n'):rep(200) },
        }
    )LUA");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return drawing() != nullptr; }, 5));
    GtkWidget* w = drawing();
    GtkWidget* scroller = gtk_widget_get_ancestor(w, GTK_TYPE_SCROLLED_WINDOW);
    ASSERT_TRUE(scroller);
    GtkAdjustment* vadj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroller));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gtk_adjustment_get_upper(vadj) > 2000.0; }, 3));

    GtkEventController* motion = findController(w, GTK_TYPE_EVENT_CONTROLLER_MOTION);
    ASSERT_TRUE(motion);
    g_signal_emit_by_name(motion, "motion", 20.0, 20.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return area::areaOverlayTexture(w) != nullptr; }, 3));
    ASSERT_GT(area::claimedBytes(), 0U);

    // Scroll far out of sight while staying mapped so DrawingArea::unseen() (not unmap) must drop the overlay
    gtk_adjustment_set_value(vadj, gtk_adjustment_get_upper(vadj));
    ASSERT_TRUE(xoj::test::waitFor(
            [&]() { return area::areaOverlayTexture(w) == nullptr && area::claimedBytes() == 0U; }, 3))
            << "overlay texture of an area scrolled out of sight must be freed after keepUnseen";
}

/// The key is known by its place: with Shift let go while it is held, it types another sign, and is still no new press
TEST_F(PluginDrawingInput, buttonRunsNotForEachRepeatWhenShiftIsLetGo) {
    startDrawing("{ kind = 'button', id = 'x', label = 'Other', run = function() end },"
                 "{ kind = 'button', id = 'b', label = 'Run', key = 'b', run = function() report('run') end }");
    ASSERT_TRUE(gtk_widget_grab_focus(blockButton("Other")));
    keyDown(GDK_KEY_B, GDK_SHIFT_MASK, 56);
    for (int i = 0; i < 4; ++i) {
        keyDown(GDK_KEY_b, GdkModifierType(0), 56);
    }
    keyUp(GDK_KEY_b, 56);
    EXPECT_LE(countLinesWith("run"), 1U);
}

/// Content without `key` and with it again, while the area has the focus: a key held after that ends with the focus
TEST_F(PluginDrawingInput, keyEndsAfterContentWithoutKey) {
    startDrawing("{ kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base, key = function(e) report('key "
                 "' .. e.key) end, keyUp = function(e) report('up ' .. e.key) end }",
                 R"LUA(
        xoj.commands.add{ id = 'with', label = 'W', run = function()
            panel:setContent{ { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base, key = function(e) report('key ' .. e.key) end, keyUp = function(e) report('up ' .. e.key) end } }
        end }
        xoj.commands.add{ id = 'without', label = 'O', run = function() panel:setContent{ { kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base } } end }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* w = drawing();
    ASSERT_TRUE(gtk_widget_grab_focus(w));
    run("without");
    run("with");
    if (gtk_window_get_focus(gtkWindow()) != w) {
        ASSERT_TRUE(gtk_widget_grab_focus(w));
    }
    gboolean handled = false;
    g_signal_emit_by_name(findController(w, GTK_TYPE_EVENT_CONTROLLER_KEY), "key-pressed", GDK_KEY_a, 38U,
                          GdkModifierType(0), &handled);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("key a") == 1; }, 3));
    gtk_widget_grab_focus(xournal->getWidget());
    EXPECT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("up a") == 1; }, 3));
}

/// On a keyboard with the key "<", the comma with Shift types the same sign
TEST_F(PluginDrawingInput, twoKeysWithTheSameSignEndEachForItself) {
    startDrawing("{ kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base, key = function(e) report('key "
                 "' .. e.key) end, keyUp = function(e) report('up ' .. e.key) end }");
    ASSERT_TRUE(waitDrawn());
    GtkEventController* keys = findController(drawing(), GTK_TYPE_EVENT_CONTROLLER_KEY);
    gboolean handled = false;
    g_signal_emit_by_name(keys, "key-pressed", GDK_KEY_less, 94U, GdkModifierType(0), &handled);
    g_signal_emit_by_name(keys, "key-pressed", GDK_KEY_comma, 59U, GdkModifierType(0), &handled);
    g_signal_emit_by_name(keys, "key-released", GDK_KEY_less, 59U, GDK_SHIFT_MASK);
    g_signal_emit_by_name(keys, "key-released", GDK_KEY_greater, 94U, GDK_SHIFT_MASK);
    xoj::test::waitFor([&]() { return output().size() == 4; }, 3);
    EXPECT_EQ(output(), (Lines{"key less", "key comma", "up comma", "up less"}));
}

/// "1" goes down, and with Shift pressed meanwhile "!" goes up
TEST_F(PluginDrawingInput, keyEndsAlsoWhenItIsLetGoWithAnotherSign) {
    startDrawing("{ kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base, key = function(e) report('key "
                 "' .. e.key) end, keyUp = function(e) report('up ' .. e.key) end }");
    ASSERT_TRUE(waitDrawn());
    GtkEventController* keys = findController(drawing(), GTK_TYPE_EVENT_CONTROLLER_KEY);
    gboolean handled = false;
    g_signal_emit_by_name(keys, "key-pressed", GDK_KEY_1, 10U, GdkModifierType(0), &handled);
    g_signal_emit_by_name(keys, "key-released", GDK_KEY_exclam, 10U, GDK_SHIFT_MASK);
    xoj::test::waitFor([&]() { return output().size() == 2; }, 3);
    EXPECT_EQ(output(), (Lines{"key 1", "up 1"}));
}

TEST_F(PluginDrawingInput, secondsOfTickHaveALimit) {
    startDrawing("{ kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base, tick = function(s) "
                 "report(s > 0.1 and 'too much' or 'tick') end }");
    ASSERT_TRUE(waitDrawn());
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("tick") >= 2; }, 3));
    g_usleep(300000);  // the app is busy
    const size_t before = output().size();
    ASSERT_TRUE(xoj::test::waitFor([&]() { return output().size() >= before + 2; }, 3));
    EXPECT_EQ(countLinesWith("too much"), 0U);
}

/// All functions of all areas share a third of the time, also those of the pointer and the drawings
TEST_F(PluginDrawingInput, slowHoverAndDrawStayInTheirThird) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'h', label = 'H', height = 60, draw = base, hover = function() burn('hover') end },
        { kind = 'drawing', id = 'd', label = 'D', height = 60,
          draw = function(a) burn('draw') return base(a) end })LUA",
                 R"LUA(
        function burn(what)
            report(what)
            local stop = os.clock() + 0.02
            while os.clock() < stop do end
        end
        xoj.commands.add{ id = 'redraw', label = 'R', run = function() panel:redraw('d') end }
    )LUA");
    ASSERT_TRUE(waitDrawn(1));
    GtkEventController* motion = findController(drawing(), GTK_TYPE_EVENT_CONTROLLER_MOTION);
    ASSERT_TRUE(motion);
    const size_t before = output().size();
    const auto started = std::chrono::steady_clock::now();
    const auto elapsed = [&]() {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    };
    for (int i = 0; elapsed() < 1500; ++i) {
        g_signal_emit_by_name(motion, "motion", 10.0 + i % 50, 20.0);
        run("redraw");
        xoj::test::runMainLoop(5);
    }
    const double part = static_cast<double>(output().size() - before) * 20 / elapsed();
    EXPECT_LT(part, 0.42) << countLinesWith("hover") << " hovers, " << countLinesWith("draw") << " drawings";
    EXPECT_GE(countLinesWith("hover"), 5U);
    EXPECT_GE(countLinesWith("draw"), 5U);
}

/// Without a drawing there is a frame at once after each hover: only the pause keeps them apart
TEST_F(PluginDrawingInput, slowHoverAloneStaysInItsThird) {
    startDrawing(R"LUA({ kind = 'drawing', id = 'h', label = 'H', height = 60, draw = base, hover = function()
        report('hover')
        local stop = os.clock() + 0.035
        while os.clock() < stop do end
    end })LUA");
    ASSERT_TRUE(waitDrawn());
    GtkEventController* motion = findController(drawing(), GTK_TYPE_EVENT_CONTROLLER_MOTION);
    ASSERT_TRUE(motion);
    const auto started = std::chrono::steady_clock::now();
    const auto elapsed = [&]() {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    };
    for (int i = 0; elapsed() < 1500; ++i) {
        g_signal_emit_by_name(motion, "motion", 10.0 + i % 50, 20.0);
        xoj::test::runMainLoop(5);
    }
    const double part = static_cast<double>(countLinesWith("hover")) * 35 / elapsed();
    EXPECT_LT(part, 0.42) << countLinesWith("hover") << " hovers";
    EXPECT_GE(countLinesWith("hover"), 5U);
}

/// Ticks come before the drawings of a frame: a slow one must not use up each turn
TEST_F(PluginDrawingInput, slowTickLeavesTimeForDrawings) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 60, draw = function(a) report('game') return base(a) end,
          tick = function()
              local stop = os.clock() + 0.012
              while os.clock() < stop do end
              panel:redraw('g') panel:redraw('other')
          end },
        { kind = 'drawing', id = 'other', label = 'O', height = 60, draw = function(a) report('other') return base(a) end }
    )LUA");
    const auto drawn = [&](size_t n) { return countLinesWith("game") >= n && countLinesWith("other") >= n; };
    EXPECT_TRUE(xoj::test::waitFor([&]() { return drawn(6); }, 5))
            << "game " << countLinesWith("game") << ", other " << countLinesWith("other");
}

/// A held key with a slow function: each repeat must not put off the drawings and ticks of the window
TEST_F(PluginDrawingInput, slowHeldKeyLeavesTimeForDrawings) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 60, draw = function(a) report('game') return base(a) end,
          key = function()
              report('key')
              local stop = os.clock() + 0.016
              while os.clock() < stop do end
              panel:redraw('g')
          end },
        { kind = 'drawing', id = 'o', label = 'O', height = 60, draw = base, tick = function() report('tick') end }
    )LUA");
    ASSERT_TRUE(waitDrawn(1));
    GtkEventController* keys = findController(drawing(), GTK_TYPE_EVENT_CONTROLLER_KEY);
    ASSERT_TRUE(keys);
    const size_t drawings = countLinesWith("game");
    const size_t ticks = countLinesWith("tick");
    const gint64 started = g_get_monotonic_time();
    gint64 next = started;
    while (g_get_monotonic_time() - started < 2000000) {
        if (g_get_monotonic_time() >= next) {  // 30 a second, as a keyboard repeats
            next += 33000;
            gboolean handled = false;
            g_signal_emit_by_name(keys, "key-pressed", GDK_KEY_a, 38U, GdkModifierType(0), &handled);
        }
        xoj::test::runMainLoop(1);
    }
    EXPECT_GE(countLinesWith("game") - drawings, 10U);
    EXPECT_GE(countLinesWith("tick") - ticks, 10U);
}

/// `key` and `release` may wait in the app, for a program or a big edit: that is no work of the areas
TEST_F(PluginDrawingInput, longWaitInKeyDoesNotStopTheAreas) {
    startDrawing(R"LUA(
        { kind = 'drawing', id = 'g', label = 'G', height = 60, draw = base,
          key = function() os.execute('sleep 1') report('key') end, tick = function() report('tick') end }
    )LUA",
                 "", "permissions=files,processes\n");
    ASSERT_TRUE(waitDrawn());
    gboolean handled = false;
    g_signal_emit_by_name(findController(drawing(), GTK_TYPE_EVENT_CONTROLLER_KEY), "key-pressed", GDK_KEY_a, 38U,
                          GdkModifierType(0), &handled);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("key") == 1; }, 5));
    const size_t ticks = countLinesWith("tick");
    const gint64 started = g_get_monotonic_time();
    EXPECT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("tick") > ticks; }, 5));
    const auto ms = (g_get_monotonic_time() - started) / 1000;
    EXPECT_LT(ms, 500);
}

/// Areas which are gone while they wait for their turn must not use it up
TEST_F(PluginDrawingInput, areasWhichAreGoneTakeNoTurn) {
    startDrawing("{ kind = 'label', text = 'empty' }", R"LUA(
        local function burn() local stop = os.clock() + 0.008 while os.clock() < stop do end end
        local function show(name, n)
            xoj.commands.add{ id = name, label = name, run = function()
                local all = {}
                for i = 1, n do
                    all[i] = { kind = 'drawing', id = name .. i, label = 'A', height = 20,
                               draw = function(a) report(name) burn() return base(a) end }
                end
                panel:setContent(all)
            end }
        end
        show('many', 12)
        show('few', 2)
    )LUA");
    run("many");
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("many") >= 1; }, 3));
    const gint64 started = g_get_monotonic_time();
    run("few");
    EXPECT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("few") >= 2; }, 5));
    const auto ms = (g_get_monotonic_time() - started) / 1000;
    EXPECT_LT(ms, 400);
}

#ifndef _WIN32
/// Keys without Ctrl, Alt or Super which are accelerators of the window go to the area, and go up there as well
TEST_F(PluginDrawingInput, realX11AcceleratorsWithoutModifierGoToTheArea) {
    startDrawing(
            "{ kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base, key = function(e) report('key ' .. "
            "e.key) end, keyUp = function(e) report('up ' .. e.key) end }",
            "xoj.commands.add{ id = 'f8', label = 'F8', accelerator = 'F8', run = function() report('command') end }");
    ASSERT_TRUE(waitDrawn());
    xoj::test::RealInput input;
    if (!input.open(gtkWindow())) {
        GTEST_SKIP() << "needs an X server (GDK_BACKEND=x11)";
    }
    ASSERT_TRUE(gtk_widget_grab_focus(drawing()));
    settle();
    input.key(0xffc5 /* F8 */, true);
    input.key(0xffc5 /* F8 */, false);
    xoj::test::waitFor([&]() { return output().size() >= 2; }, 3);
    EXPECT_EQ(output(), (Lines{"key F8", "up F8"}));
}

/// The state of Ctrl and Shift comes from the server: Ctrl+J is for the app, and Shift let go makes no new press
TEST_F(PluginDrawingInput, realX11ControlIsForTheAppAndShiftMakesNoNewPress) {
    startDrawing("{ kind = 'drawing', id = 'g', label = 'G', height = 100, draw = base, key = function(e) report('key "
                 "' .. e.key .. (e.shift and ' shift' or '')) end },"
                 "{ kind = 'button', id = 'x', label = 'Other', run = function() end },"
                 "{ kind = 'button', id = 'b', label = 'Run', key = 'b', run = function() report('run') end }");
    ASSERT_TRUE(waitDrawn());
    xoj::test::RealInput input;
    if (!input.open(gtkWindow())) {
        GTEST_SKIP() << "needs an X server (GDK_BACKEND=x11)";
    }
    constexpr unsigned long CONTROL = 0xffe3;
    constexpr unsigned long SHIFT = 0xffe1;
    ASSERT_TRUE(gtk_widget_grab_focus(drawing()));
    settle();
    input.key(CONTROL, true);
    input.key('j', true);
    input.key('j', false);
    input.key(CONTROL, false);
    input.key(SHIFT, true);
    input.key('k', true);
    input.key('k', false);
    input.key(SHIFT, false);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !output().empty(); }, 3));
    settle();
    EXPECT_EQ(output(), (Lines{"key k shift"}));

    ASSERT_TRUE(gtk_widget_grab_focus(blockButton("Other")));
    settle();
    input.key(SHIFT, true);
    input.key('b', true);
    input.key(SHIFT, false);
    xoj::test::runMainLoop(900);  // the server repeats it after 0.5 s or so
    input.key('b', false);
    settle();
    EXPECT_LE(countLinesWith("run"), 1U);
}
#endif

#ifndef _WIN32
/// Real X11 events through XTest: hover, drag across setContent, double click, Escape cancel, plain wheel vs Ctrl+wheel
TEST_F(PluginDrawingInput, realX11DragDoubleClickEscapeAndWheel) {
    startWith(R"LUA(
        local panel = xoj.panels.add{ id = 'p', label = 'P', icon = 'view-list-symbolic' }
        local function base(a)
            return { { kind = 'path', points = { 0, 0, a.width, 0, a.width, a.height, 0, a.height }, fill = 0x204080 } }, 'box'
        end
        local gen = 0
        local function show()
            gen = gen + 1
            local myGen = gen
            panel:setContent{
                { kind = 'drawing', id = 'g', label = 'Graph', height = 160, cursor = 'crosshair', draw = base,
                  press = function(e, g)
                      g.n = (g.n or 0) + 1
                      report(('press c=%d gen=%d size=%dx%d'):format(e.clicks, myGen, e.width, e.height))
                      show()
                  end,
                  move = function(e, g)
                      report(('move n=%d gen=%d'):format(g.n or 0, myGen))
                  end,
                  release = function(e, g)
                      report(('release c=%d n=%d gen=%d'):format(e.clicks, g.n or 0, myGen))
                  end,
                  cancel = function(g)
                      report(('cancel n=%d'):format(g.n or 0))
                  end,
                  hover = function(e)
                      report(('hover size=%dx%d'):format(e.width, e.height))
                  end,
                  zoom = function(e)
                      report(('zoom %.2f dx=%.0f dy=%.0f size=%dx%d'):format(
                          e.factor, e.dx, e.dy, e.width, e.height))
                  end },
                { kind = 'label', text = ('line\n'):rep(120) },
            }
        end
        show()
    )LUA");
    ASSERT_TRUE(waitDrawn());
    xoj::test::RealInput input;
    if (!input.open(gtkWindow())) {
        GTEST_SKIP() << "needs an X server (GDK_BACKEND=x11)";
    }
    GtkWidget* w = drawing();
    GtkWidget* scroller = gtk_widget_get_ancestor(w, GTK_TYPE_SCROLLED_WINDOW);
    ASSERT_TRUE(scroller);
    GtkAdjustment* vadj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroller));
    ASSERT_GT(gtk_adjustment_get_upper(vadj), gtk_adjustment_get_page_size(vadj));

    // 1. Hover
    input.moveTo(w, 40, 60);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("hover ") >= 1; }, 3));

    // 2. Plain wheel down over the drawing area ALWAYS scrolls the panel, never calls zoom
    const double scrollBefore = gtk_adjustment_get_value(vadj);
    input.wheel(true);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gtk_adjustment_get_value(vadj) > scrollBefore; }, 3))
            << "plain wheel must scroll the panel";
    EXPECT_EQ(countLinesWith("zoom "), 0U);
    gtk_adjustment_set_value(vadj, 0);
    settle();

    // 3. Ctrl + wheel up calls zoom with factor > 1 and does NOT scroll the panel
    input.moveTo(w, 50, 70);
    const double beforeCtrl = gtk_adjustment_get_value(vadj);
    input.key(0xffe3 /* Control_L */, true);
    input.wheel(false);
    input.key(0xffe3 /* Control_L */, false);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("zoom ") == 1; }, 3));
    EXPECT_DOUBLE_EQ(gtk_adjustment_get_value(vadj), beforeCtrl);
    EXPECT_TRUE(lastLineWith("zoom ").starts_with("zoom 1.25 dx=0 dy=0")) << lastLineWith("zoom ");

    // 4. Real drag across setContent keeps g and delivers at least three motions (M1)
    input.moveTo(w, 30, 50);
    input.button(true);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("press ") == 1; }, 3));
    for (int step = 1; step <= 4; ++step) {
        input.moveTo(w, 30 + step * 15, 50 + step * 10);
        settle();
    }
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("move ") >= 3; }, 3))
            << "real pointer drag must deliver at least three move calls";
    input.button(false);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("release ") == 1; }, 3));
    EXPECT_NE(lastLineWith("release ").find("n=1 gen=2"), std::string::npos) << lastLineWith("release ");

    // 5. Real Escape during drag calls cancel(g), not release, and motion with button still held does not hover (C3)
    const size_t releasesBeforeEsc = countLinesWith("release ");
    input.moveTo(w, 40, 60);
    input.button(true);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("press ") == 2; }, 3));
    const size_t hoversBeforeEsc = countLinesWith("hover ");
    input.key(0xff1b /* Escape */, true);
    input.key(0xff1b /* Escape */, false);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("cancel ") == 1; }, 3));
    input.moveTo(w, 55, 65);
    xoj::test::runMainLoop(80);
    EXPECT_EQ(countLinesWith("hover "), hoversBeforeEsc)
            << "hover must not run while button 1 is still held after Escape";
    input.button(false);
    xoj::test::runMainLoop(80);
    EXPECT_EQ(countLinesWith("release "), releasesBeforeEsc);

    // 6. Real double click reports clicks = 2
    input.moveTo(w, 60, 80);
    input.button(true);
    input.button(false);
    input.button(true);
    input.button(false);
    ASSERT_TRUE(xoj::test::waitFor(
            [&]() {
                for (const auto& l: output()) {
                    if (l.find("press c=2 ") != std::string::npos) {
                        return true;
                    }
                }
                return false;
            },
            3));

    // 7. Right button (button 3) does not call press and motion while held does not call hover (C3)
    const size_t pressesBeforeRight = countLinesWith("press ");
    input.moveTo(w, 40, 40);
    settle();  // the hover of this motion comes with the next frame
    const size_t hoversBeforeRight = countLinesWith("hover ");
    input.button(3, true);
    input.moveTo(w, 60, 50);
    xoj::test::runMainLoop(80);
    EXPECT_EQ(countLinesWith("hover "), hoversBeforeRight) << "hover must not run while right button is held";
    input.button(3, false);
    xoj::test::runMainLoop(80);
    EXPECT_EQ(countLinesWith("press "), pressesBeforeRight);
}

/// Real X11 key input: focus by click, held key with auto-repeat, and keyUp firing once when focus leaves
TEST_F(PluginDrawingInput, realX11HeldKeyAndFocusLoss) {
    startWith(R"LUA(
        local panel = xoj.panels.add{ id = 'p', label = 'P', icon = 'view-list-symbolic' }
        local function base(a)
            return { { kind = 'path', points = { 0, 0, a.width, 0, a.width, a.height, 0, a.height }, fill = 0x204080 } }, 'box'
        end
        panel:setContent{
            { kind = 'drawing', id = 'g', label = 'Keys', height = 120, draw = base,
              key = function(e) report(('key %s rep=%s'):format(e.key, tostring(e.repeated))) end,
              keyUp = function(e) report(('up %s rep=%s'):format(e.key, tostring(e.repeated))) end },
            { kind = 'button', id = 'other', label = 'Other', run = function() report('btn') end },
        }
    )LUA");
    ASSERT_TRUE(waitDrawn());
    xoj::test::RealInput input;
    if (!input.open(gtkWindow())) {
        GTEST_SKIP() << "needs an X server (GDK_BACKEND=x11)";
    }
    GtkWidget* w = drawing();
    ASSERT_TRUE(w);

    // Click the drawing area to give it keyboard focus
    input.moveTo(w, 40, 40);
    input.button(true);
    input.button(false);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gtk_window_get_focus(gtkWindow()) == w; }, 3));

    // Hold 'a' down: initial press arrives with repeated = false, then hold briefly and move focus away with Tab
    input.key(0x0061 /* a */, true);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("key a rep=false") == 1; }, 3));
    xoj::test::waitFor([&]() { return countLinesWith("key a rep=true") >= 1; }, 1);
    input.key(0xff09 /* Tab */, true);
    input.key(0xff09 /* Tab */, false);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gtk_window_get_focus(gtkWindow()) != w; }, 3));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return countLinesWith("up a rep=false") == 1; }, 3))
            << "keyUp must fire once when focus leaves the area while the key is still held";

    // Releasing 'a' after focus left must not fire a second keyUp
    input.key(0x0061 /* a */, false);
    xoj::test::runMainLoop(80);
    EXPECT_EQ(countLinesWith("up a "), 1U);
}
#endif

}  // namespace

#endif
