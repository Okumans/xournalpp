/*
 * Xournal++
 *
 * panel:setContent: font, color, background and padding of blocks
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include <adwaita.h>
#include <gtest/gtest.h>

#include "../gui/SidebarGtkFixture.h"  // for PoisonFreedMemory
#include "control/settings/Settings.h"
#include "gui/blocks/Colors.h"  // for showColors, accentShades, HUES

#include "PanelDriver.h"

#ifdef ENABLE_PLUGINS

using xoj::test::runMainLoop;

namespace {

const std::vector<std::string> HUES = {"gray", "red",  "orange", "yellow", "green",
                                       "teal", "blue", "purple", "pink",   "accent"};

std::string withBlocks(const std::string& rest) {
    return R"LUA(
xoj = require('xoj')
function cmd(id, run) return xoj.commands.add{ id = id, label = 'Do ' .. id, run = run } end
p = xoj.panels.add{ id = 'p', label = 'Things', icon = 'view-list-symbolic' }
function set(content) p:setContent(content) end
function try(content)
    local ok, message = pcall(set, content)
    report(ok and 'ok' or message)
end
HUES = { 'gray', 'red', 'orange', 'yellow', 'green', 'teal', 'blue', 'purple', 'pink', 'accent' }
BLOCK = '\u{2588}\u{2588}'  -- the middle of it has the color of the text, and nothing of what is behind
)LUA" + rest;
}

struct Rgb {
    double r, g, b;
};
double luminance(Rgb c) {
    const auto linear = [](double x) { return x <= 0.04045 ? x / 12.92 : std::pow((x + 0.055) / 1.055, 2.4); };
    return 0.2126 * linear(c.r) + 0.7152 * linear(c.g) + 0.0722 * linear(c.b);
}
double contrast(Rgb a, Rgb b) {
    const double x = luminance(a) + 0.05, y = luminance(b) + 0.05;
    return x > y ? x / y : y / x;
}

/// What a widget draws, as pixels
class Picture {
public:
    explicit Picture(GtkWidget* widget):
            width(widget ? gtk_widget_get_width(widget) : 0),
            height(widget ? gtk_widget_get_height(widget) : 0),
            pixels(static_cast<size_t>(std::max(1, width * height)) * 4) {
        if (!widget) {
            ADD_FAILURE() << "there is nothing to draw";
            return;
        }
        GdkPaintable* paintable = gtk_widget_paintable_new(widget);
        GtkSnapshot* snapshot = gtk_snapshot_new();
        gdk_paintable_snapshot(paintable, snapshot, width, height);
        GskRenderNode* node = gtk_snapshot_free_to_node(snapshot);
        EXPECT_TRUE(node);
        if (node) {
            const graphene_rect_t all = GRAPHENE_RECT_INIT(0, 0, static_cast<float>(width), static_cast<float>(height));
            GdkTexture* texture =
                    gsk_renderer_render_texture(gtk_native_get_renderer(gtk_widget_get_native(widget)), node, &all);
            gdk_texture_download(texture, pixels.data(), static_cast<size_t>(width) * 4);
            g_object_unref(texture);
            gsk_render_node_unref(node);
        }
        g_object_unref(paintable);
    }
    /// The pixel over `under`, which shows where nothing is drawn
    Rgb at(int x, int y, Rgb under = {0, 0, 0}) const {
        EXPECT_TRUE(x >= 0 && y >= 0 && x < width && y < height) << x << " " << y;
        const uint8_t* p =
                &pixels[static_cast<size_t>(std::clamp(y, 0, height - 1) * width + std::clamp(x, 0, width - 1)) * 4];
        const double clear = 1.0 - p[3] / 255.0;  // Premultiplied, in the order of cairo
        return {p[2] / 255.0 + clear * under.r, p[1] / 255.0 + clear * under.g, p[0] / 255.0 + clear * under.b};
    }

private:
    int width, height;
    std::vector<uint8_t> pixels;
};

class PluginColors: public PanelTest {
protected:
    void TearDown() override {
        adw_style_manager_set_color_scheme(adw_style_manager_get_default(), ADW_COLOR_SCHEME_DEFAULT);
        gtk_widget_set_default_direction(GTK_TEXT_DIR_LTR);
        PanelTest::TearDown();
    }
    void setWidth(int width) {
        control->getSettings()->setSidebarWidth(width);
        window->updateScrollbarSidebarPosition();
        runMainLoop(250);
    }
    static const char* keyOf(GtkWidget* w) {
        return static_cast<const char*>(g_object_get_data(G_OBJECT(w), "xoj-block"));
    }
    GtkWidget* content() const {
        return findWidget(GTK_WIDGET(gtkWindow()), [](GtkWidget* w) {
            return keyOf(w) && std::string(keyOf(w)) == "column " && gtk_widget_get_mapped(w);
        });
    }
    GtkWidget* block(const std::string& key) const {
        return findWidget(GTK_WIDGET(gtkWindow()),
                          [&](GtkWidget* w) { return keyOf(w) && key == keyOf(w) && gtk_widget_get_mapped(w); });
    }
    /// The label which is seen, of the block
    GtkWidget* seen(const std::string& key) const {
        GtkWidget* holder = block(key);
        return holder ? findWidget(holder,
                                   [](GtkWidget* w) {
                                       return GTK_IS_LABEL(w) && gtk_widget_get_child_visible(w) &&
                                              gtk_widget_get_mapped(w);
                                   }) :
                        nullptr;
    }
    static graphene_rect_t boundsIn(GtkWidget* w, GtkWidget* outer) {
        graphene_rect_t bounds{};
        EXPECT_TRUE(w && gtk_widget_compute_bounds(w, outer, &bounds));
        return bounds;
    }
    /// As the user does it, in the settings of the app
    void theme(bool dark) {
        control->getSettings()->setThemeVariant(dark ? THEME_VARIANT_FORCE_DARK : THEME_VARIANT_FORCE_LIGHT);
        window->updateColorscheme();
        runMainLoop(400);
        EXPECT_EQ(adw_style_manager_get_dark(adw_style_manager_get_default()), dark);
    }
    /// The color behind the blocks: where the view has its room at the start
    Rgb panelColor() const {
        GtkWidget* window = GTK_WIDGET(gtkWindow());
        const auto at = boundsIn(content(), window);
        return Picture(window).at(static_cast<int>(at.origin.x) + 2, static_cast<int>(at.origin.y) + 2);
    }
    /// The text of each label whose text is made of full blocks, against what is beside it
    void expectReadable(double least, const std::function<bool(const std::string&)>& which = {}) {
        const Rgb panel = panelColor();
        const Picture picture(content());
        size_t checked = 0;
        std::function<void(GtkWidget*)> visit = [&](GtkWidget* w) {
            if (GTK_IS_LABEL(w) && gtk_widget_get_mapped(w) && gtk_widget_get_child_visible(w) &&
                (!which || which(keyOf(gtk_widget_get_parent(w)) ? keyOf(gtk_widget_get_parent(w)) : ""))) {
                int x = 0, y = 0;
                gtk_label_get_layout_offsets(GTK_LABEL(w), &x, &y);
                PangoRectangle first;
                pango_layout_index_to_pos(gtk_label_get_layout(GTK_LABEL(w)), 0, &first);
                const auto bounds = boundsIn(w, content());
                const int cx = static_cast<int>(bounds.origin.x) + x + PANGO_PIXELS(first.x + first.width / 2);
                const int cy = static_cast<int>(bounds.origin.y) + y + PANGO_PIXELS(first.y + first.height / 2);
                const Rgb text = picture.at(cx, cy, panel);
                const Rgb behind = picture.at(static_cast<int>(bounds.origin.x) - 4, cy, panel);
                std::string what = keyOf(gtk_widget_get_parent(w)) ? keyOf(gtk_widget_get_parent(w)) : "?";
                EXPECT_GE(contrast(text, behind), least) << what;
                ++checked;
            }
            for (GtkWidget* c = gtk_widget_get_first_child(w); c; c = gtk_widget_get_next_sibling(c)) {
                visit(c);
            }
        };
        visit(content());
        EXPECT_GT(checked, 0U);
    }
    static Lines classesOf(GtkWidget* w) {
        Lines classes;
        char** all = gtk_widget_get_css_classes(w);
        for (char** c = all; *c; ++c) {
            classes.emplace_back(*c);
        }
        g_strfreev(all);
        return classes;
    }
};

/// Every text color, the plain and the dimmed text and those with a meaning, on the panel and on each background
const std::string EVERY_PAIR = R"LUA(
local function texts(on)
    local t = {
        { kind = 'label', id = on .. '.plain', text = BLOCK },
        { kind = 'label', id = on .. '.dimmed', style = 'dimmed', text = BLOCK },
        { kind = 'label', id = on .. '.error', style = 'error', text = BLOCK },
        { kind = 'label', id = on .. '.success', style = 'success', text = BLOCK },
        { kind = 'label', id = on .. '.warning', style = 'warning', text = BLOCK },
    }
    for _, hue in ipairs(HUES) do
        t[#t + 1] = { kind = 'label', id = on .. '.' .. hue, color = hue, text = BLOCK }
    end
    return t
end
local all = texts('panel')
for _, hue in ipairs(HUES) do
    local c = texts(hue)
    c.kind, c.id, c.background, c.gap = 'column', 'on.' .. hue, hue, 'xs'
    all[#all + 1] = c
end
all.gap = 'xs'
set(all)
)LUA";

TEST_F(PluginColors, everyPairOfTextAndBackgroundCanBeRead) {
    startWith(withBlocks(EVERY_PAIR));
    for (const bool dark: {false, true}) {
        SCOPED_TRACE(dark ? "dark" : "light");
        theme(dark);
        expectReadable(4.5);
    }
}

/// The setting of the system cannot be set from here: what the app does on it is called
TEST_F(PluginColors, everyPairCanBeReadInHighContrast) {
    startWith(withBlocks(EVERY_PAIR));
    for (const bool dark: {false, true}) {
        SCOPED_TRACE(dark ? "dark" : "light");
        theme(dark);
        xoj::blocks::showColors(dark, true);
        runMainLoop(200);
        expectReadable(4.5);
        // Colored words have much more
        expectReadable(7.0, [](const std::string& key) {
            const std::string id = key.substr(key.rfind('.') + 1);
            return id == "error" || id == "success" || id == "warning" ||
                   std::find(HUES.begin(), HUES.end(), id) != HUES.end();
        });
        xoj::blocks::showColors(dark, false);
    }
}

/// The colors of the nine accents of libadwaita: their shades are calculated while the program runs
TEST_F(PluginColors, theShadesOfAnyAccentCanBeRead) {
    const auto parsed = [](const char* color) {
        GdkRGBA c{};
        gdk_rgba_parse(&c, color);
        return c;
    };
    const auto rgb = [](const GdkRGBA& c) { return Rgb{c.red, c.green, c.blue}; };
    for (const char* accent: {"#3584e4", "#2190a4", "#3a944a", "#c88800", "#ed5b00", "#e62d42", "#d56199", "#9141ac",
                              "#6f8396", "#ffff00", "#000080"}) {
        for (const bool dark: {false, true}) {
            for (const bool high: {false, true}) {
                SCOPED_TRACE(std::string(accent) + (dark ? " dark" : " light") + (high ? " high contrast" : ""));
                const auto shades = xoj::blocks::accentShades(parsed(accent), dark, high);
                const double least = high ? 7.0 : 4.5;
                EXPECT_GE(contrast(rgb(shades.text), rgb(shades.background)), least);
                EXPECT_GE(contrast(rgb(shades.text), rgb(parsed(dark ? "#2e2e32" : "#ebebed"))), least);
                for (const auto& hue: xoj::blocks::HUES) {
                    if (const char* background = (dark ? hue.dark : hue.light).background) {
                        EXPECT_GE(contrast(rgb(shades.text), rgb(parsed(background))), least) << hue.name;
                    }
                }
            }
        }
    }
}

/// A color of the author's own: the app takes black or white
TEST_F(PluginColors, aTextOnAColorOfOnesOwnCanBeRead) {
    startWith(withBlocks(R"LUA(
local colors = { '#000000', '#ffffff', '#1a5fb4', '#f9f06b', '#808080', '#767676', '#ff0000', '#00ff00', '#0000ff' }
local all = {}
for i, color in ipairs(colors) do
    all[i] = { kind = 'label', id = 'c' .. i, background = color, text = BLOCK }
end
set(all)
)LUA"));
    for (const bool dark: {false, true}) {
        SCOPED_TRACE(dark ? "dark" : "light");
        theme(dark);
        expectReadable(4.5);
    }
}

TEST_F(PluginColors, errorsNameTheValueAndChangeNothing) {
    const std::vector<std::pair<std::string, std::string>> WRONG = {
            {"color = 'navy'",
             "color = \"navy\": use gray, red, orange, yellow, green, teal, blue, purple, pink or accent"},
            {"font = 'comic'", "font = \"comic\": use sans, serif, mono or hand"},
            {"background = 'navy'", "background = \"navy\": use gray, red, orange, yellow, green, teal, blue, purple, "
                                    "pink, accent or \"#rrggbb\""},
            {"background = '#12345'", "background = \"#12345\": use gray"},
            {"background = '#12345g'", "background = \"#12345g\": use gray"},
            {"style = 'accent'", "style = \"accent\": use heading, dimmed, success, warning or error"},
            {"style = 'error', color = 'red'",
             "style = \"error\" and color = \"red\": both set the color of the text, use one"},
            {"style = 'dimmed', color = 'blue'",
             "style = \"dimmed\" and color = \"blue\": both set the color of the text, use one"},
            {"background = '#123456', color = 'red'",
             "background = \"#123456\": the app picks the color of the text on a color of your own"},
            {"background = '#123456', style = 'success'",
             "background = \"#123456\": the app picks the color of the text on a color of your own"},
            {"padding = 'huge'", "padding = \"huge\": use none, xs, sm, md, lg, xl or 2xl"},
    };
    std::string script = withBlocks("set{ { kind = 'label', text = 'Before' } }\n");
    for (const auto& [options, message]: WRONG) {
        script += "try{ { kind = 'label', text = 'x', " + options + " } }\n";
    }
    script += R"LUA(
try{ { kind = 'row', background = '#123456' } }
try{ { kind = 'column', background = 'navy' } }
try{ { kind = 'button', label = 'x', run = print, color = 'red' } }
try{ { kind = 'row', color = 'red' } }
try{ background = 'red' }
try{ { kind = 'label', text = 'x', style = 'heading', color = 'red', bold = true } }
try{ { kind = 'label', text = 'x', style = 'heading', background = '#123456' } }
)LUA";
    startWith(script);
    const Lines said = output();
    ASSERT_EQ(said.size(), WRONG.size() + 7);
    for (size_t i = 0; i < WRONG.size(); ++i) {
        EXPECT_NE(said[i].find(WRONG[i].second), std::string::npos) << said[i];
    }
    const size_t n = WRONG.size();
    EXPECT_NE(said[n].find("background = \"#123456\": a color of your own is for a label only"), std::string::npos)
            << said[n];
    EXPECT_NE(said[n + 1].find("background = \"navy\": use gray"), std::string::npos) << said[n + 1];
    EXPECT_NE(said[n + 2].find("a button has no option \"color\""), std::string::npos) << said[n + 2];
    EXPECT_NE(said[n + 3].find("a row has no option \"color\""), std::string::npos) << said[n + 3];
    EXPECT_NE(said[n + 4].find("the content has no option \"background\""), std::string::npos) << said[n + 4];
    EXPECT_EQ(said[n + 5], "ok");
    EXPECT_EQ(said[n + 6], "ok");
}

/// Nothing but the look changes: the widgets, what is marked and where the keyboard is stay
TEST_F(PluginColors, anotherLookKeepsWidgetMarkAndKeyboard) {
    startWith(withBlocks(R"LUA(
local function show(label, box)
    local t = { kind = 'label', id = 't', size = 'lg', text = 'Words which can be marked' }
    for k, v in pairs(label) do t[k] = v end
    local c = { kind = 'column', id = 'c', t, { kind = 'button', id = 'b', label = 'Go', run = print } }
    for k, v in pairs(box) do c[k] = v end
    set{ c }
end
show({}, {})
cmd('look', function() show({ font = 'hand', color = 'red', background = 'blue' }, { background = 'green' }) end)
cmd('own', function() show({ font = 'mono', background = '#f9f06b' }, {}) end)
cmd('plain', function() show({}, {}) end)
)LUA"));
    GtkWidget* holder = block("label t");
    GtkWidget* label = seen("label t");
    GtkWidget* button = block("button b");
    ASSERT_TRUE(holder && label && button);
    gtk_label_select_region(GTK_LABEL(label), 2, 8);
    gtk_widget_grab_focus(button);
    settle();
    for (const char* step: {"look", "own", "plain"}) {
        SCOPED_TRACE(step);
        run(step);
        EXPECT_EQ(block("label t"), holder);
        EXPECT_EQ(seen("label t"), label);
        EXPECT_EQ(block("button b"), button);
        EXPECT_EQ(gtk_window_get_focus(gtkWindow()), button);
        int from = 0, to = 0;
        ASSERT_TRUE(gtk_label_get_selection_bounds(GTK_LABEL(label), &from, &to));
        EXPECT_EQ(std::make_pair(from, to), std::make_pair(2, 8));
    }
    // And nothing of the other looks is left
    const Lines classes = classesOf(holder);
    EXPECT_TRUE(std::none_of(classes.begin(), classes.end(),
                             [](const std::string& c) { return c.starts_with("blocks-bg") || c == "blocks-on"; }));
}

/// Another box around it, and another look at the same time
TEST_F(PluginColors, aMarkedLabelOnAColorKeepsAllWhereverItGoes) {
    startWith(withBlocks(R"LUA(
local b = { kind = 'button', id = 'b', label = 'Go', run = print }
local function t(color, padding)
    return { kind = 'label', id = 't', size = 'lg', background = color, padding = padding, text = 'Words which can be marked' }
end
local function box(grow, label) return { kind = 'column', id = 'c', background = 'green', grow = grow, label } end
set{ b, t('#f9f06b') }
cmd('move', function() set{ b, box(false, t('#1a5fb4', 'lg')) } end)
cmd('grow', function() set{ b, box(true, t('blue')) } end)
cmd('back', function() set{ b, t('#f9f06b') } end)
)LUA"));
    GtkWidget* holder = block("label t");
    GtkWidget* label = seen("label t");
    ASSERT_TRUE(holder && label);
    gtk_widget_set_focusable(label, true);  // As a click does
    gtk_widget_grab_focus(label);
    gtk_label_select_region(GTK_LABEL(label), 5, 9);
    settle();
    for (const char* step: {"move", "grow", "back"}) {
        SCOPED_TRACE(step);
        run(step);
        runMainLoop(300);  // GTK may take the keyboard away later
        EXPECT_EQ(block("label t"), holder);
        EXPECT_EQ(seen("label t"), label);
        EXPECT_EQ(gtk_window_get_focus(gtkWindow()), label);
        int from = 0, to = 0;
        ASSERT_TRUE(gtk_label_get_selection_bounds(GTK_LABEL(label), &from, &to));
        EXPECT_EQ(std::make_pair(from, to), std::make_pair(5, 9));
    }
}

/// A language which is written from the right
TEST_F(PluginColors, backgroundsFromRightToLeft) {
    gtk_widget_set_default_direction(GTK_TEXT_DIR_RTL);
    startWith(withBlocks(R"LUA(
set{
    { kind = 'label', id = 'own', background = '#123456', text = 'Tag' },
    { kind = 'column', id = 'c', align = 'start', { kind = 'label', id = 'tag', background = 'red', text = 'Tag' } },
    { kind = 'row', id = 'r', background = 'blue', padding = 'xs', align = 'start',
      { kind = 'label', id = 'one', text = 'One' }, { kind = 'label', id = 'two', text = 'Two' } },
}
)LUA"));
    GtkWidget* own = block("label own");
    GtkWidget* column = block("column c");
    GtkWidget* row = block("row r");
    ASSERT_TRUE(own && column && row);
    // The same room on both sides, and the color under both
    const auto text = boundsIn(seen("label own"), own);
    EXPECT_EQ(static_cast<int>(text.origin.x), 12);
    EXPECT_EQ(static_cast<int>(text.size.width), gtk_widget_get_width(own) - 24);
    const Picture picture(own);
    for (const int x: {4, gtk_widget_get_width(own) - 5}) {
        EXPECT_NEAR(picture.at(x, gtk_widget_get_height(own) / 2).b * 255, 0x56, 1.5) << x;
    }
    // What stands at the start stands at the right
    const auto tag = boundsIn(block("label tag"), column);
    EXPECT_LT(tag.size.width, static_cast<float>(gtk_widget_get_width(column)));
    EXPECT_NEAR(tag.origin.x + tag.size.width, gtk_widget_get_width(column), 1);
    const auto one = boundsIn(block("label one"), row);
    const auto two = boundsIn(block("label two"), row);
    EXPECT_NEAR(one.origin.x + one.size.width, gtk_widget_get_width(row) - 4, 1);
    EXPECT_LT(two.origin.x, one.origin.x);
}

/// A free color is drawn by the block: nothing is made for it which would stay
TEST_F(PluginColors, manyColorsOfOnesOwnLeaveNothingBehind) {
    startWith(withBlocks(R"LUA(
local n = 0
local function show()
    n = n + 1
    set{ { kind = 'label', id = 't', background = string.format('#%02x%02x40', n * 3 % 256, n * 7 % 256), text = 'x' } }
end
show()
cmd('next', show)
)LUA"));
    GtkWidget* holder = block("label t");
    ASSERT_TRUE(holder);
    const size_t classes = classesOf(holder).size();
    for (int i = 0; i < 80; ++i) {
        ASSERT_TRUE(control->getCommands().run("calltest.next"));
        runMainLoop(10);
    }
    settle();
    EXPECT_EQ(block("label t"), holder);
    EXPECT_EQ(classesOf(holder).size(), classes);
    // The last one is what is drawn: #%02x%02x40 of the 81st
    const Rgb drawn = Picture(holder).at(4, gtk_widget_get_height(holder) / 2);
    EXPECT_NEAR(drawn.r * 255, 81 * 3 % 256, 1.5);
    EXPECT_NEAR(drawn.g * 255, 81 * 7 % 256, 1.5);
    EXPECT_NEAR(drawn.b * 255, 0x40, 1.5);
}

TEST_F(PluginColors, theShadesChangeWithTheThemeWhileThePanelIsOpen) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'column', id = 'c', background = 'red', { kind = 'label', text = 'On red' } } }
)LUA"));
    const auto background = [this]() {
        GtkWidget* c = block("column c");
        return Picture(c).at(4, gtk_widget_get_height(c) / 2);
    };
    theme(false);
    EXPECT_NEAR(background().r * 255, 0xfe, 1.5);
    theme(true);
    EXPECT_NEAR(background().r * 255, 0x66, 1.5);
    theme(false);
    EXPECT_NEAR(background().r * 255, 0xfe, 1.5);
}

/// A background brings room of `md`, two thirds of it above and below a label; `padding` says otherwise
TEST_F(PluginColors, theRoomInsideOfABackground) {
    startWith(withBlocks(R"LUA(
local function l(id, options)
    local t = { kind = 'label', id = id, text = 'Tag' }
    for k, v in pairs(options) do t[k] = v end
    return t
end
set{
    l('plain', {}),
    l('md', { background = 'red' }),
    l('sm', { background = 'red', padding = 'sm' }),
    l('own', { background = '#123456' }),
    l('bare', { padding = 'lg' }),
    l('none', { background = 'red', padding = 'none' }),
    { kind = 'column', id = 'c', background = 'blue', { kind = 'label', id = 'in', text = 'In' } },
    { kind = 'row', id = 'r', background = 'blue', padding = 'xs', { kind = 'label', id = 'inr', text = 'In' } },
}
)LUA"));
    setWidth(300);  // A narrower panel has no padding over 16
    const auto room = [this](const std::string& outer, const std::string& inner) {
        const auto at = boundsIn(seen(inner), block(outer));
        return std::make_pair(static_cast<int>(at.origin.x), static_cast<int>(at.origin.y));
    };
    EXPECT_EQ(room("label plain", "label plain"), std::make_pair(0, 0));
    EXPECT_EQ(room("label md", "label md"), std::make_pair(12, 8));
    EXPECT_EQ(room("label sm", "label sm"), std::make_pair(6, 4));
    EXPECT_EQ(room("label own", "label own"), std::make_pair(12, 8));
    EXPECT_EQ(room("label bare", "label bare"), std::make_pair(18, 12));
    EXPECT_EQ(room("label none", "label none"), std::make_pair(0, 0));
    EXPECT_EQ(room("column c", "label in"), std::make_pair(12, 12));
    EXPECT_EQ(room("row r", "label inr"), std::make_pair(4, 4));
    setWidth(180);
    settle();
    EXPECT_EQ(room("label bare", "label bare"), std::make_pair(16, 11));
}

/// The fonts are those which were asked for: the one of the text tool comes with the program
TEST_F(PluginColors, theFonts) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'label', id = 'sans', font = 'sans', text = 'abc' }, { kind = 'label', id = 'hand', font = 'hand', text = 'abc' },
     { kind = 'label', id = 'mono', font = 'mono', text = 'abc' }, { kind = 'label', id = 'serif', font = 'serif', text = 'abc' } }
)LUA"));
    const auto familyOf = [this](const std::string& id) -> std::string {
        GtkWidget* label = seen("label " + id);
        if (!label) {
            return "none";
        }
        PangoLayoutIter* iter = pango_layout_get_iter(gtk_label_get_layout(GTK_LABEL(label)));
        const PangoLayoutRun* run = pango_layout_iter_get_run_readonly(iter);
        std::string family;
        if (run) {
            PangoFontDescription* d = pango_font_describe(run->item->analysis.font);
            family = pango_font_description_get_family(d);
            pango_font_description_free(d);
        }
        pango_layout_iter_free(iter);
        return family;
    };
    EXPECT_EQ(familyOf("hand"), "Excalifont");
    EXPECT_NE(familyOf("mono"), familyOf("sans"));
    EXPECT_NE(familyOf("serif"), familyOf("sans"));
}

}  // namespace

#endif
