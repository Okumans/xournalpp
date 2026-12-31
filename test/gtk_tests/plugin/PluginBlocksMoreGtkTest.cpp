/*
 * Xournal++
 *
 * The blocks "picture" and "progress" of a panel, and the key of a button
 *
 * @license GNU GPLv2 or later
 */

#include <string>
#include <vector>

#include <cairo.h>
#include <gtest/gtest.h>

#include "util/PathUtil.h"

#include "BlocksDriver.h"
#include "DamagedPng.h"

#ifdef ENABLE_PLUGINS

using xoj::test::runMainLoop;

namespace {

class PluginMoreBlocks: public PluginBlocks {
protected:
    /// A red PNG in the folder of the plugin. After the plugin was added, before it is started
    static void writePicture(const std::string& name, int width, int height, double red = 1, double blue = 0) {
        cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
        cairo_t* cr = cairo_create(surface);
        cairo_set_source_rgb(cr, red, 0, blue);
        cairo_paint(cr);
        cairo_destroy(cr);
        const fs::path file = Util::getConfigSubfolder("plugins") / "calltest" / name;
        EXPECT_EQ(cairo_surface_write_to_png(surface, Util::toGFilename(file).c_str()), CAIRO_STATUS_SUCCESS);
        cairo_surface_destroy(surface);
    }

    /// The plugin, its pictures, then the window
    void startWithPictures(const std::string& script, const std::vector<std::tuple<std::string, int, int>>& pictures) {
        addPlugin("calltest", withBlocks(script), "api=2\npermissions=files\n");
        for (const auto& [name, width, height]: pictures) {
            writePicture(name, width, height);
        }
        startWindow();
        openPanel();
    }

    /// What the widget has on the screen, as ARGB32 words, row by row
    static std::vector<guint32> pixelsOf(GtkWidget* w) {
        const int width = gtk_widget_get_width(w);
        const int height = gtk_widget_get_height(w);
        xoj::util::GObjectSPtr<GdkPaintable> paintable(gtk_widget_paintable_new(w), xoj::util::adopt);
        GtkSnapshot* snapshot = gtk_snapshot_new();
        gdk_paintable_snapshot(paintable.get(), snapshot, width, height);
        GskRenderNode* node = gtk_snapshot_free_to_node(snapshot);
        std::vector<guint32> pixels(static_cast<size_t>(width * height), 0);
        if (node) {
            const graphene_rect_t all = GRAPHENE_RECT_INIT(0, 0, static_cast<float>(width), static_cast<float>(height));
            GdkTexture* texture =
                    gsk_renderer_render_texture(gtk_native_get_renderer(gtk_widget_get_native(w)), node, &all);
            gdk_texture_download(texture, reinterpret_cast<guchar*>(pixels.data()), static_cast<gsize>(width) * 4);
            g_object_unref(texture);
            gsk_render_node_unref(node);
        }
        return pixels;
    }
    /// How many pixels of the block are this red or blue one, and where the last of them ends
    struct Painted {
        int width = 0;
        int height = 0;
    };
    static Painted painted(GtkWidget* w, guint32 color = 0xffff0000) {
        const auto pixels = pixelsOf(w);
        const int width = gtk_widget_get_width(w);
        Painted result;
        for (size_t i = 0; i < pixels.size(); ++i) {
            if (pixels[i] == color) {
                result.width = std::max(result.width, static_cast<int>(i) % width + 1);
                result.height = std::max(result.height, static_cast<int>(i) / width + 1);
            }
        }
        return result;
    }
    /// The picture is made ready beside the window, so it comes a moment later
    void waitForPaint(const std::string& key, guint32 color = 0xffff0000) {
        ASSERT_TRUE(block(key)) << key;
        EXPECT_TRUE(xoj::test::waitFor(
                [&]() {
                    settle();
                    return painted(block(key), color).width > 0;
                },
                20))
                << key;
    }
    std::string problemOf(const std::string& content) {
        startWith(withBlocks("cmd('t', function() try(" + content + ") end)"));
        run("t");
        return output().empty() ? "" : output().back();
    }
    static bool hasProperty(GtkWidget* w, GtkAccessibleProperty property, const char* expected) {
        char* problem = gtk_test_accessible_check_property(GTK_ACCESSIBLE(w), property, expected);
        const bool same = !problem;
        g_free(problem);
        return same;
    }
};

// ------------------------------------------------------------------------------------------------- picture

TEST_F(PluginMoreBlocks, aPictureIsNeverLargerThanItIsAndAtMost400High) {
    startWithPictures(R"LUA(
set{
    { kind = 'picture', id = 'small', label = 'Small', image = xoj.image('small.png') },
    { kind = 'picture', id = 'tall', label = 'Tall', image = xoj.image('tall.png') },
    { kind = 'picture', id = 'wide', label = 'Wide', image = xoj.image('wide.png') },
}
)LUA",
                      {{"small.png", 40, 30}, {"tall.png", 100, 1000}, {"wide.png", 2000, 100}});
    waitForPaint("picture small");
    waitForPaint("picture tall");
    waitForPaint("picture wide");
    const Painted small = painted(block("picture small"));
    EXPECT_EQ(small.width, 40);
    EXPECT_EQ(small.height, 30);
    EXPECT_EQ(gtk_widget_get_height(block("picture small")), 30);
    const Painted tall = painted(block("picture tall"));
    EXPECT_EQ(tall.width, 40);
    EXPECT_EQ(tall.height, 400);
    // As wide as the panel, and as high as that makes it
    const int inner = gtk_widget_get_width(block("picture wide"));
    const Painted wide = painted(block("picture wide"));
    EXPECT_NEAR(wide.width, inner, 1);
    EXPECT_NEAR(wide.height, inner / 20, 1);
    expectInside();
}

TEST_F(PluginMoreBlocks, aPictureStandsWhereItsColumnSays) {
    startWithPictures(R"LUA(
set{ align = 'center', { kind = 'picture', id = 'p', label = 'Small', image = xoj.image('small.png') } }
)LUA",
                      {{"small.png", 40, 30}});
    waitForPaint("picture p");
    const auto bounds = boundsOf(block("picture p"));
    const float inside = bounds.origin.x + static_cast<float>(painted(block("picture p")).width) - 20;
    EXPECT_NEAR(inside, static_cast<float>(gtk_widget_get_width(content())) / 2, 3);
}

TEST_F(PluginMoreBlocks, aPictureSaysItsLabelToScreenReaders) {
    startWithPictures(R"LUA(
set{ { kind = 'picture', id = 'p', label = 'A leaf in the sun', image = xoj.image('small.png') } }
)LUA",
                      {{"small.png", 40, 30}});
    GtkWidget* picture = gtk_widget_get_first_child(block("picture p"));
    ASSERT_TRUE(picture);
    EXPECT_EQ(gtk_accessible_get_accessible_role(GTK_ACCESSIBLE(picture)), GTK_ACCESSIBLE_ROLE_IMG);
    EXPECT_TRUE(hasProperty(picture, GTK_ACCESSIBLE_PROPERTY_LABEL, "A leaf in the sun"));
}

TEST_F(PluginMoreBlocks, anotherPictureOfTheSameIdIsShownInItsPlace) {
    startWithPictures(R"LUA(
function show(name) set{ { kind = 'picture', id = 'p', label = name, image = xoj.image(name) } } end
show('a.png')
cmd('next', function() show('b.png') end)
)LUA",
                      {{"a.png", 40, 30}, {"b.png", 60, 50}});
    waitForPaint("picture p");
    GtkWidget* before = block("picture p");
    run("next");
    waitForPaint("picture p");
    EXPECT_EQ(block("picture p"), before);
    EXPECT_TRUE(xoj::test::waitFor([&]() {
        settle();
        return painted(before).height == 50;
    }));
}

TEST_F(PluginMoreBlocks, aPictureWhichChangesOnTheDiskStaysUntilItIsReadAgain) {
    startWithPictures(R"LUA(
old = xoj.image('a.png')
function show(image) set{ { kind = 'picture', id = 'p', label = 'A', image = image } } end
show(old)
cmd('same', function() show(old) end)
cmd('new', function() show(xoj.image('a.png')) end)
)LUA",
                      {{"a.png", 40, 30}});
    waitForPaint("picture p");
    writePicture("a.png", 40, 80);
    run("same");
    EXPECT_EQ(painted(block("picture p")).height, 30);
    run("new");
    EXPECT_TRUE(xoj::test::waitFor([&]() {
        settle();
        return painted(block("picture p")).height == 80;
    }));
}

TEST_F(PluginMoreBlocks, picturesOverTheLimitShowTheirLabel) {
    // 13 megapixels each: three fit into the 50 of a panel. The same picture twice counts once
    startWithPictures(R"LUA(
local content, read = {}, {}
for i, name in ipairs{ 'a', 'b', 'c', 'a', 'd' } do
    read[name] = read[name] or xoj.image(name .. '.png')
    content[i] = { kind = 'picture', id = 'p' .. i, label = 'Picture ' .. name, image = read[name] }
end
set(content)
)LUA",
                      {{"a.png", 3600, 3600}, {"b.png", 3600, 3600}, {"c.png", 3600, 3600}, {"d.png", 3600, 3600}});
    for (const char* key: {"picture p1", "picture p2", "picture p3", "picture p4"}) {
        waitForPaint(key);
    }
    EXPECT_TRUE(text("Picture d"));
    EXPECT_FALSE(text("Picture a"));
    EXPECT_EQ(painted(block("picture p5")).width, 0);
}

TEST_F(PluginMoreBlocks, aDamagedPictureShowsASmallSignAndItsLabel) {
    addPlugin("calltest", withBlocks(R"LUA(
set{ { kind = 'picture', id = 'p', label = 'A map of the harbour', image = xoj.image('a.png') } }
)LUA"),
              "api=2\npermissions=files\n");
    writePicture("a.png", 400, 300);
    xoj::test::damagePixelsOf(Util::getConfigSubfolder("plugins") / "calltest" / "a.png");
    startWindow();
    openPanel();
    ASSERT_TRUE(block("picture p"));
    EXPECT_TRUE(xoj::test::waitFor([&]() {
        settle();
        return text("A map of the harbour") != nullptr;
    }));
    EXPECT_TRUE(findWidget(block("picture p"),
                           [](GtkWidget* w) { return GTK_IS_IMAGE(w) && gtk_widget_get_mapped(w); }));
    // Small, not the room which the picture would have taken
    EXPECT_LT(gtk_widget_get_height(block("picture p")), 100);
    expectInside();
}

TEST_F(PluginMoreBlocks, errorsOfAPicture) {
    const std::vector<std::pair<std::string, std::string>> WRONG = {
            {"{ { kind = 'picture', label = 'a' } }", "block 1: a picture needs \"image\", from xoj.image()"},
            {"{ { kind = 'picture', label = 'a', image = 'a.png' } }",
             "block 1: \"image\" must be a picture, from xoj.image()"},
            {"{ { kind = 'picture', label = 'a', image = {} } }",
             "block 1: \"image\" must be a picture, from xoj.image()"},
    };
    std::string commands;
    for (size_t i = 0; i < WRONG.size(); ++i) {
        commands += "cmd('t" + std::to_string(i) + "', function() try(" + WRONG[i].first + ") end)\n";
    }
    startWith(withBlocks(commands));
    for (size_t i = 0; i < WRONG.size(); ++i) {
        run("t" + std::to_string(i));
        ASSERT_EQ(output().size(), i + 1);
        EXPECT_NE(output().back().find(WRONG[i].second), std::string::npos) << output().back();
    }
}

TEST_F(PluginMoreBlocks, aPictureNeedsALabel) {
    startWithPictures(R"LUA(
cmd('t', function() try{ { kind = 'picture', image = xoj.image('a.png') } } end)
)LUA",
                      {{"a.png", 4, 4}});
    run("t");
    ASSERT_EQ(output().size(), 1U);
    EXPECT_NE(output()[0].find("block 1: a picture needs \"label\""), std::string::npos) << output()[0];
}

// ------------------------------------------------------------------------------------------------- progress

TEST_F(PluginMoreBlocks, progressShowsItsWordsAboveABar) {
    startWith(withBlocks(R"LUA(
function show(value) set{ { kind = 'progress', id = 'p', label = 'Card 2 of 4', value = value },
                          { kind = 'label', id = 'next', text = 'Below' } } end
show(0.25)
cmd('more', function() show(1) end)
)LUA"));
    GtkWidget* progress = block("progress p");
    ASSERT_TRUE(progress);
    GtkWidget* bar =
            findWidget(progress, [](GtkWidget* w) { return GTK_IS_PROGRESS_BAR(w) && gtk_widget_get_mapped(w); });
    ASSERT_TRUE(bar);
    ASSERT_TRUE(text("Card 2 of 4"));
    EXPECT_LT(boundsOf(text("Card 2 of 4")).origin.y, boundsOf(bar).origin.y);
    EXPECT_DOUBLE_EQ(gtk_progress_bar_get_fraction(GTK_PROGRESS_BAR(bar)), 0.25);
    EXPECT_TRUE(hasProperty(bar, GTK_ACCESSIBLE_PROPERTY_LABEL, "Card 2 of 4"));
    // What follows stands one step further away: 18 in place of 12
    const auto p = boundsOf(progress);
    EXPECT_NEAR(boundsOf(block("label next")).origin.y - (p.origin.y + p.size.height), 18, 0.5);
    run("more");
    EXPECT_EQ(block("progress p"), progress);
    EXPECT_DOUBLE_EQ(gtk_progress_bar_get_fraction(GTK_PROGRESS_BAR(bar)), 1);
    expectInside();
}

TEST_F(PluginMoreBlocks, progressWithoutAValueMoves) {
    startWith(withBlocks("set{ { kind = 'progress', id = 'p', label = 'Working' } }"));
    GtkWidget* bar = findWidget(block("progress p"), [](GtkWidget* w) { return GTK_IS_PROGRESS_BAR(w); });
    ASSERT_TRUE(bar);
    const auto first = pixelsOf(bar);
    EXPECT_TRUE(xoj::test::waitFor([&]() {
        runMainLoop(100);
        return pixelsOf(bar) != first;
    }));
}

TEST_F(PluginMoreBlocks, errorsOfProgress) {
    const std::vector<std::pair<std::string, std::string>> WRONG = {
            {"{ { kind = 'progress' } }", "block 1: a progress needs \"label\""},
            {"{ { kind = 'progress', label = 'a', value = 'half' } }", "block 1: \"value\" must be a number"},
            {"{ { kind = 'progress', label = 'a', value = 2 } }", "block 1: \"value\" must be a number from 0 to 1"},
            {"{ { kind = 'progress', label = 'a', value = -0.5 } }", "\"value\" must be a number from 0 to 1"},
            {"{ { kind = 'progress', label = 'a', value = 0/0 } }", "\"value\" must be a number from 0 to 1"},
    };
    std::string commands;
    for (size_t i = 0; i < WRONG.size(); ++i) {
        commands += "cmd('t" + std::to_string(i) + "', function() try(" + WRONG[i].first + ") end)\n";
    }
    startWith(withBlocks(commands));
    for (size_t i = 0; i < WRONG.size(); ++i) {
        run("t" + std::to_string(i));
        ASSERT_EQ(output().size(), i + 1);
        EXPECT_NE(output().back().find(WRONG[i].second), std::string::npos) << output().back();
    }
}

// ------------------------------------------------------------------------------------------------- key

const char* const RATING = R"LUA(
local function say(what) return function() report(what) end end
function show()
    set{
        { kind = 'label', id = 'front', text = 'Question' },
        { kind = 'list', id = 'l', label = 'Cards', rows = { { id = 1, label = 'Row' } }, run = say('row') },
        { kind = 'row',
          { kind = 'button', id = 'again', label = 'Again', key = '1', run = say('again') },
          { kind = 'button', id = 'good', label = 'Good', key = '2', description = 'It was right', run = say('good') },
          { kind = 'button', id = 'known', label = 'Known', key = 'K', run = say('known') },
          { kind = 'button', id = 'off', label = 'Off', key = '3', enabled = false, run = say('off') },
          { kind = 'button', id = 'show', label = 'Show', key = 'space', run = say('show') } },
    }
end
show()
cmd('show', show)
)LUA";

class PluginButtonKeys: public PluginMoreBlocks {
protected:
    void SetUp() override {
        PluginMoreBlocks::SetUp();
        startWith(withBlocks(RATING));
        letButtonsAge();
    }
    void focusBlock(const std::string& key) {
        ASSERT_TRUE(block(key)) << key;
        ASSERT_TRUE(gtk_widget_grab_focus(block(key)));
        settle();
    }
    Lines press(guint keyval, GdkModifierType state = GdkModifierType(0)) {
        const size_t before = output().size();
        key(keyval, state);
        // Space presses a button only a moment later
        if (keyval == GDK_KEY_space) {
            runMainLoop(400);
        }
        const Lines all = output();
        return Lines(all.begin() + static_cast<std::ptrdiff_t>(before), all.end());
    }
};

TEST_F(PluginButtonKeys, aKeyPressesItsButtonWhileTheKeyboardIsInThePanel) {
    focusBlock("button again");
    EXPECT_EQ(press(GDK_KEY_2), Lines{"good"});
    EXPECT_EQ(press(GDK_KEY_KP_1), Lines{"again"});
    EXPECT_EQ(press(GDK_KEY_k), Lines{"known"});
    EXPECT_EQ(press(GDK_KEY_K, GDK_LOCK_MASK), Lines{"known"});
    EXPECT_EQ(press(GDK_KEY_k, GDK_CONTROL_MASK), Lines{});
    EXPECT_EQ(press(GDK_KEY_k, GDK_SHIFT_MASK), Lines{});
    EXPECT_EQ(press(GDK_KEY_9), Lines{});
    // Disabled: nothing happens, and the key does not go on to choose a color
    EXPECT_TRUE(keyDown(GDK_KEY_3));
    keyUp(GDK_KEY_3);
    EXPECT_EQ(output().back(), "known");
}

TEST_F(PluginButtonKeys, withTheKeyboardOutsideOfThePanelAKeyIsNoPress) {
    ASSERT_TRUE(gtk_widget_grab_focus(window->getXournal()->getWidget()));
    settle();
    EXPECT_EQ(press(GDK_KEY_1), Lines{});
}

TEST_F(PluginButtonKeys, aHeldKeyRunsOneButtonOnly) {
    focusBlock("button again");
    keyDown(GDK_KEY_1);
    keyDown(GDK_KEY_1);
    keyDown(GDK_KEY_1);
    keyUp(GDK_KEY_1);
    EXPECT_EQ(output(), Lines{"again"});
    EXPECT_EQ(press(GDK_KEY_1), Lines{"again"});
}

TEST_F(PluginButtonKeys, spaceIsForWhatHasTheKeyboardAndPressesSomething) {
    // A button presses itself, a row of a list is run
    focusBlock("button good");
    EXPECT_EQ(press(GDK_KEY_space), Lines{"good"});
    focus("Row");
    EXPECT_EQ(press(GDK_KEY_space), Lines{"row"});
    // Text which is marked by the user has the keyboard, and presses nothing
    GtkWidget* front =
            findWidget(block("label front"), [](GtkWidget* w) { return GTK_IS_LABEL(w) && gtk_widget_get_mapped(w); });
    ASSERT_TRUE(front);
    gtk_widget_set_focusable(front, true);
    ASSERT_TRUE(gtk_widget_grab_focus(front));
    settle();
    EXPECT_EQ(press(GDK_KEY_space), Lines{"show"});
}

TEST_F(PluginButtonKeys, theKeyIsToldInTheTooltipAndToScreenReaders) {
    EXPECT_STREQ(gtk_widget_get_tooltip_text(block("button again")), "Again (1)");
    EXPECT_STREQ(gtk_widget_get_tooltip_text(block("button good")), "It was right (2)");
    EXPECT_STREQ(gtk_widget_get_tooltip_text(block("button known")), "Known (K)");
    EXPECT_STREQ(gtk_widget_get_tooltip_text(block("button show")), "Show (Space)");
    EXPECT_TRUE(hasProperty(block("button good"), GTK_ACCESSIBLE_PROPERTY_KEY_SHORTCUTS, "2"));
}

TEST_F(PluginMoreBlocks, errorsOfAKey) {
    const std::vector<std::pair<std::string, std::string>> WRONG = {
            {"{ { kind = 'button', label = 'a', run = print, key = 'F1' } }",
             "block 1: key = \"F1\": use a letter, a digit or \"space\""},
            {"{ { kind = 'button', label = 'a', run = print, key = '+' } }", "use a letter, a digit or \"space\""},
            {"{ { kind = 'button', label = 'a', run = print, key = 1 } }", "block 1: \"key\" must be a text"},
            {"{ { kind = 'button', label = 'a', run = print, key = 'a' },"
             "  { kind = 'button', label = 'b', run = print, key = 'A' } }",
             "block 2: there is another button with the key \"A\""},
    };
    std::string commands;
    for (size_t i = 0; i < WRONG.size(); ++i) {
        commands += "cmd('t" + std::to_string(i) + "', function() try(" + WRONG[i].first + ") end)\n";
    }
    startWith(withBlocks(commands));
    for (size_t i = 0; i < WRONG.size(); ++i) {
        run("t" + std::to_string(i));
        ASSERT_EQ(output().size(), i + 1);
        EXPECT_NE(output().back().find(WRONG[i].second), std::string::npos) << output().back();
    }
}

}  // namespace

#endif
