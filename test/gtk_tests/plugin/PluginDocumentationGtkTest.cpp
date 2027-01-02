/*
 * Xournal++
 *
 * docs/plugins: the examples are scripts which load
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "control/toolstyle/ToolController.h"
#include "gui/blocks/DrawingArea.h"

#include "InstalledPluginFixture.h"
#include "LuaApiFixture.h"
#include "PanelDriver.h"
#include "WaitFor.h"
#include "config-test.h"

#ifdef ENABLE_PLUGINS

namespace {

const fs::path PROJECT{std::u8string(PROJECT_SOURCE_DIR)};

std::string textOf(const fs::path& file) {
    std::ifstream in(file);
    std::ostringstream text;
    text << in.rdbuf();
    EXPECT_FALSE(text.str().empty()) << file;
    return text.str();
}

std::string pageOf(const char* name) { return textOf(PROJECT / "docs" / "plugins" / name); }

std::vector<std::string> examples(const char* name) {
    const std::string page = pageOf(name);
    const std::string begin = "```lua\n";
    std::vector<std::string> found;
    for (size_t at = page.find(begin); at != std::string::npos; at = page.find(begin, at)) {
        at += begin.size();
        found.push_back(page.substr(at, page.find("```", at) - at));
    }
    return found;
}

class PluginDocumentation: public LuaApiTest {
protected:
    void SetUp() override {
        LuaApiTest::SetUp();
        destroyMessageDialogs();
    }
};

TEST_F(PluginDocumentation, everyExampleOfAFormLoads) {
    const auto all = examples("forms.md");
    ASSERT_GE(all.size(), 5U);
    const std::string stamp = (PROJECT / "plugins" / "DrawingTools" / "stamp.png").string();
    for (const std::string& example: all) {
        // A plugin brings its pictures along
        TestPlugin& p = load("for _, name in ipairs{ 'stamp.png', 'note.png' } do\n"
                             "  local from = assert(io.open([==[" +
                                     stamp +
                                     "]==], 'rb'))\n"
                                     "  local to = assert(io.open(resultFile:gsub('[^/]*$', name), 'wb'))\n"
                                     "  to:write(from:read('a')); to:close(); from:close()\nend\n" +
                                     example,
                             "api=2\npermissions=files\n");
        EXPECT_TRUE(p.valid()) << p.loadProblem() << "\n" << example;
        plugins.clear();
    }
}

/// The tool examples of drawing.md are pressed and dragged: their items are read without errors
TEST_F(PluginDocumentation, everyExampleOfADrawingDraws) {
    const auto all = examples("drawing.md");
    ASSERT_EQ(all.size(), 5U);
    size_t toolCount = 0;
    for (const std::string& example: all) {
        if (example.find("xoj.tools.add") == std::string::npos) {
            continue;
        }
        ++toolCount;
        TestPlugin& p = load(example, "api=2\npermissions=\n");
        ASSERT_TRUE(p.valid()) << p.loadProblem() << "\n" << example;
        ASSERT_TRUE(control->getToolController().selectTool("test.example")) << example;
        pump();
        view->onButtonPressEvent(pos(100, 200));
        view->onMotionNotifyEvent(pos(220, 130));
        xoj::test::runMainLoop();  // `move` runs with a frame
        EXPECT_TRUE(messageDialogs().empty()) << example;
        view->onButtonReleaseEvent(pos(220, 130));
        pump();
        ASSERT_TRUE(control->getToolController().selectTool("xournalpp.pen"));
        plugins.clear();
    }
    EXPECT_EQ(toolCount, 2U);
}

/// The commands of document.md run on a page with two pictures and a long text, all selected
TEST_F(PluginDocumentation, everyExampleOfTheDocumentDoesItsWork) {
    const auto all = examples("document.md");
    ASSERT_EQ(all.size(), 3U);
    const std::vector<std::vector<std::string>> expected = {
            {"true false false", "1 3"}, {"false false false", "2 4"}, {"false true false", "1 3"}};
    const auto path = [](const char* name) { return "[==[" + (PROJECT / name).string() + "]==]"; };
    for (size_t i = 0; i < all.size(); ++i) {
        TestPlugin& p = load("xoj.commands.add = function(command) go = command.run end\n" + all[i] + R"lua(
function run()
  local page = xoj.document.currentPage()
  xoj.document.edit("Prepare", function()
    for i, name in ipairs{ )lua" +
                             path("plugins/DrawingTools/stamp.png") + ", " +
                             path("test/files/page-patterns/dotted-config.png") + R"lua( } do
      page.layerInUse:insert{ kind = "image", image = xoj.image(name), x = 50 * i, y = 50, width = 40, height = 40 }
    end
    page.layerInUse:insert{ kind = "text", text = ("word "):rep(200), x = 5, y = 200 }
  end)
  assert(xoj.document.select(page.layerInUse:elements()))
  go()
  local one, two, text = table.unpack(page:layer(1):elements())
  report(one.image.bytes == two.image.bytes, text.wrap == page.width / 2, one.link)
  report(#page:layers(), #page:elements())
  if page:layer(2) then assert(page:layer(2):elements()[1].link == page) end
end
)lua");
        ASSERT_TRUE(p.valid()) << p.loadProblem() << "\n" << all[i];
        ASSERT_TRUE(p.call("run")) << all[i];
        pump();
        EXPECT_EQ(p.output(), expected[i]) << all[i];
        undo();
        undo();
        EXPECT_FALSE(canUndo()) << "the example is one step";
        plugins.clear();
    }
}

class PluginDrawingExamples: public PanelTest {
protected:
    GtkWidget* drawing() const {
        return findWidget(GTK_WIDGET(gtkWindow()),
                          [](GtkWidget* w) { return std::string(G_OBJECT_TYPE_NAME(w)) == "XojDrawingArea"; });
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
    GtkWidget* blockButton(const std::string& text) const {
        GtkWidget* lbl = label(text);
        return lbl ? gtk_widget_get_ancestor(lbl, GTK_TYPE_BUTTON) : nullptr;
    }
    bool waitDrawn() const {
        return xoj::test::waitFor([&]() { return drawing() && xoj::blocks::test::areaTexture(drawing()) != nullptr; },
                                  5);
    }
};

/// The three drawing-area examples of drawing.md (graph plotter, color wheel, snake) load, draw and respond to input
TEST_F(PluginDrawingExamples, plotterWheelAndSnakeWorkEndToEnd) {
    const auto all = examples("drawing.md");
    std::vector<std::string> panelExamples;
    for (const std::string& ex: all) {
        if (ex.find("xoj.panels.add") != std::string::npos) {
            panelExamples.push_back(ex);
        }
    }
    ASSERT_EQ(panelExamples.size(), 3U);

    addPlugin("plotter", panelExamples[0], "api=2\npermissions=\n");
    addPlugin("wheel", panelExamples[1], "api=2\npermissions=\n");
    addPlugin("snake", panelExamples[2], "api=2\npermissions=\n");
    startWindow();

    // 1. Graph plotter: draw, drag, hover overlay, Ctrl+wheel zoom, keys, add formula
    openPanel("plotter.graphs");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* graph = drawing();
    ASSERT_TRUE(graph);
    EXPECT_TRUE(xoj::blocks::test::areaError(graph).empty());
    GtkEventController* motion = findController(graph, GTK_TYPE_EVENT_CONTROLLER_MOTION);
    GtkEventController* click = findController(graph, GTK_TYPE_GESTURE_CLICK);
    GtkEventController* drag = findController(graph, GTK_TYPE_GESTURE_DRAG);
    GtkEventController* keyCtrl = findController(graph, GTK_TYPE_EVENT_CONTROLLER_KEY);
    ASSERT_TRUE(motion && click && drag && keyCtrl);

    g_signal_emit_by_name(motion, "motion", 60.0, 40.0);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return xoj::blocks::test::areaOverlayTexture(graph) != nullptr; }, 3));
    g_signal_emit_by_name(click, "pressed", 1, 50.0, 50.0);
    g_signal_emit_by_name(drag, "drag-update", 20.0, -15.0);
    g_signal_emit_by_name(click, "released", 1, 70.0, 35.0);
    EXPECT_TRUE(xoj::blocks::test::areaWheel(graph, -1.0, true, 50.0, 50.0));
    gboolean handled = FALSE;
    g_signal_emit_by_name(keyCtrl, "key-pressed", GDK_KEY_Left, 0U, GdkModifierType(0), &handled);
    EXPECT_TRUE(handled);
    g_signal_emit_by_name(keyCtrl, "key-released", GDK_KEY_Left, 0U, GdkModifierType(0));
    g_signal_emit_by_name(keyCtrl, "key-pressed", GDK_KEY_plus, 0U, GDK_SHIFT_MASK, &handled);
    g_signal_emit_by_name(keyCtrl, "key-released", GDK_KEY_plus, 0U, GDK_SHIFT_MASK);
    g_signal_emit_by_name(keyCtrl, "key-pressed", GDK_KEY_0, 0U, GdkModifierType(0), &handled);
    g_signal_emit_by_name(keyCtrl, "key-released", GDK_KEY_0, 0U, GdkModifierType(0));
    settle();
    EXPECT_TRUE(xoj::blocks::test::areaError(graph).empty());
    EXPECT_TRUE(messageDialogs().empty());

    // 2. Color wheel: draw, drag wheel & brightness bar across setContent, arrow/Shift keys, Use button
    openPanel("wheel.wheel");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* wheel = drawing();
    ASSERT_TRUE(wheel);
    EXPECT_TRUE(xoj::blocks::test::areaError(wheel).empty());
    GtkEventController* wClick = findController(wheel, GTK_TYPE_GESTURE_CLICK);
    GtkEventController* wDrag = findController(wheel, GTK_TYPE_GESTURE_DRAG);
    GtkEventController* wKey = findController(wheel, GTK_TYPE_EVENT_CONTROLLER_KEY);
    ASSERT_TRUE(wClick && wDrag && wKey);

    g_signal_emit_by_name(wClick, "pressed", 1, 80.0, 80.0);
    g_signal_emit_by_name(wDrag, "drag-update", 25.0, 10.0);
    g_signal_emit_by_name(wClick, "released", 1, 105.0, 90.0);
    g_signal_emit_by_name(wKey, "key-pressed", GDK_KEY_Right, 0U, GDK_SHIFT_MASK, &handled);
    EXPECT_TRUE(handled);
    g_signal_emit_by_name(wKey, "key-released", GDK_KEY_Right, 0U, GDK_SHIFT_MASK);
    settle();
    GtkWidget* useBtn = blockButton("Use it for the tool");
    ASSERT_TRUE(useBtn);
    gtk_widget_activate(useBtn);
    settle();
    EXPECT_TRUE(xoj::blocks::test::areaError(wheel).empty());
    EXPECT_TRUE(messageDialogs().empty());

    // 3. Snake: idle initially (0 frames), Play gives focus & starts tick, arrows/swipe turn, wall ends game & stops
    openPanel("snake.snake");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* board = drawing();
    ASSERT_TRUE(board);
    EXPECT_TRUE(xoj::blocks::test::areaError(board).empty());
    GtkWidget* playBtn = blockButton("Play");
    ASSERT_TRUE(playBtn);
    gtk_widget_activate(playBtn);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gtk_window_get_focus(gtkWindow()) == board; }, 3));

    // Turn down with arrow key and wait for the snake to hit the bottom wall ("Play again")
    GtkEventController* sKey = findController(board, GTK_TYPE_EVENT_CONTROLLER_KEY);
    ASSERT_TRUE(sKey);
    g_signal_emit_by_name(sKey, "key-pressed", GDK_KEY_Down, 0U, GdkModifierType(0), &handled);
    EXPECT_TRUE(handled);
    g_signal_emit_by_name(sKey, "key-released", GDK_KEY_Down, 0U, GdkModifierType(0));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return blockButton("Play again") != nullptr; }, 5))
            << "snake tick must advance the game until wall collision triggers Game over";
    EXPECT_TRUE(xoj::blocks::test::areaError(board).empty());
    EXPECT_TRUE(messageDialogs().empty());

    // Once game is over (no tick), frames stop completely
    g_object_set(gtk_settings_get_default(), "gtk-overlay-scrolling", FALSE, nullptr);
    GdkFrameClock* clock = gtk_widget_get_frame_clock(GTK_WIDGET(gtkWindow()));
    bool quiet = false;
    for (int i = 0; i < 10 && !quiet; ++i) {
        const gint64 before = gdk_frame_clock_get_frame_counter(clock);
        xoj::test::runMainLoop(200);
        quiet = gdk_frame_clock_get_frame_counter(clock) == before;
    }
    EXPECT_TRUE(quiet) << "snake must stop ticking and waking frames after Game over";
    gtk_settings_reset_property(gtk_settings_get_default(), "gtk-overlay-scrolling");
}

/// The slider example in docs/plugins/panels.md draws and updates when clicked and dragged
TEST_F(PluginDrawingExamples, sliderExampleInPanelsMdWorksEndToEnd) {
    const auto all = examples("panels.md");
    std::string slider;
    for (const std::string& ex: all) {
        if (ex.find("id = \"slider\"") != std::string::npos) {
            slider = ex;
            break;
        }
    }
    ASSERT_FALSE(slider.empty()) << "slider example not found in docs/plugins/panels.md";
    addPlugin("sliderex", slider, "api=2\npermissions=\n");
    startWindow();
    openPanel("sliderex.slider");
    ASSERT_TRUE(waitDrawn());
    GtkWidget* area = drawing();
    ASSERT_TRUE(area);
    EXPECT_TRUE(xoj::blocks::test::areaError(area).empty());
    GtkEventController* click = findController(area, GTK_TYPE_GESTURE_CLICK);
    GtkEventController* drag = findController(area, GTK_TYPE_GESTURE_DRAG);
    ASSERT_TRUE(click && drag);
    const int width = gtk_widget_get_width(area);
    ASSERT_GT(width, 20);
    GdkTexture* before = xoj::blocks::test::areaTexture(area);
    ASSERT_TRUE(before);
    // Drag near the right end so value moves from 50% towards 100% and redraws
    g_signal_emit_by_name(click, "pressed", 1, static_cast<double>(width - 10), 18.0);
    g_signal_emit_by_name(drag, "drag-update", -10.0, 0.0);
    g_signal_emit_by_name(click, "released", 1, static_cast<double>(width - 20), 18.0);
    ASSERT_TRUE(xoj::test::waitFor(
            [&]() {
                GdkTexture* now = xoj::blocks::test::areaTexture(area);
                return now != nullptr && now != before && xoj::blocks::test::areaError(area).empty();
            },
            3));
    settle();
    EXPECT_TRUE(messageDialogs().empty());
}

TEST_F(PluginDocumentation, theStampIsTheOneWhichIsShipped) {
    EXPECT_NE(pageOf("forms.md").find(textOf(PROJECT / "plugins" / "DrawingTools" / "stamp.lua")), std::string::npos);
}

TEST_F(PluginDocumentation, everyExampleOfAPanelLoads) {
    const auto all = examples("panels.md");
    ASSERT_EQ(all.size(), 9U);
    for (const std::string& example: all) {
        TestPlugin& p = load(example, "api=2\npermissions=\n");
        EXPECT_TRUE(p.valid()) << p.loadProblem() << "\n" << example;
        pump();
        EXPECT_TRUE(messageDialogs().empty()) << example;
        plugins.clear();
    }
}

TEST_F(PluginDocumentation, theFlashcardsAreThoseWhichAreShipped) {
    EXPECT_NE(pageOf("panels.md").find(textOf(PROJECT / "plugins" / "Flashcards" / "main.lua")), std::string::npos);
}

TEST_F(PluginDocumentation, theHeadingsAreThoseWhichAreShipped) {
    EXPECT_NE(pageOf("panels.md").find(textOf(PROJECT / "plugins" / "Headings" / "main.lua")), std::string::npos);
}

}  // namespace

#endif
