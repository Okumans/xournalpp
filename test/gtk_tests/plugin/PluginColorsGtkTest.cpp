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
    /// The line around each refused control, against what is beside it. A switch is red all over
    void expectOutlines(const std::string& theme) {
        const Rgb panel = panelColor();
        const Picture picture(content());
        size_t checked = 0;
        std::function<void(GtkWidget*)> visit = [&](GtkWidget* w) {
            if (gtk_widget_has_css_class(w, "field-refused") && !GTK_IS_SWITCH(w) && gtk_widget_get_mapped(w)) {
                const auto at = boundsIn(w, content());
                const int left = static_cast<int>(at.origin.x);
                const int y = static_cast<int>(at.origin.y + at.size.height / 2);
                EXPECT_GE(contrast(picture.at(left - 1, y, panel), picture.at(left - 4, y, panel)), 3.0)
                        << theme << " " << gtk_widget_get_css_name(w) << " at " << left << " " << y;
                ++checked;
            }
            for (GtkWidget* c = gtk_widget_get_first_child(w); c; c = gtk_widget_get_next_sibling(c)) {
                visit(c);
            }
        };
        visit(content());
        EXPECT_GT(checked, 40U) << theme;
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

/// Fields on the panel and in a row or a column with a background: the name, what is typed and the message are read
TEST_F(PluginColors, fieldsOnEveryBackgroundCanBeRead) {
    startWith(withBlocks(R"LUA(
local all = { gap = 'xs' }
local refused = function() return BLOCK end
for i, hue in ipairs{ 'none', table.unpack(HUES) } do
    all[i] = { kind = 'column', id = 'on.' .. hue, background = hue ~= 'none' and hue or nil,
        { kind = 'text', id = hue .. '.text', label = BLOCK, default = BLOCK },
        { kind = 'text', id = hue .. '.refused', label = BLOCK, default = BLOCK, check = refused },
        { kind = 'text', id = hue .. '.lines', label = BLOCK, default = BLOCK, lines = 2, check = refused },
        { kind = 'number', id = hue .. '.number', label = BLOCK, default = 8, min = 0, max = 9, check = refused },
        { kind = 'choice', id = hue .. '.choice', label = BLOCK, choices = { BLOCK }, check = refused },
        { kind = 'file', id = hue .. '.file', label = BLOCK, description = BLOCK, check = refused } }
end
all[#all + 1] = { kind = 'button', id = 'all', label = 'Check', needsValid = true, run = function() end }
set(all)
)LUA"));
    setWidth(320);
    runMainLoop(600);  // A button which has just appeared takes no click
    GtkWidget* check = findWidget(block("button all"), [](GtkWidget* w) { return GTK_IS_BUTTON(w); });
    ASSERT_TRUE(check);
    g_signal_emit_by_name(check, "clicked");
    runMainLoop(300);
    // The keyboard went to the first refused field, and its text is marked
    gtk_window_set_focus(gtkWindow(), nullptr);
    for (const bool dark: {false, true}) {
        SCOPED_TRACE(dark ? "dark" : "light");
        theme(dark);
        const Rgb panel = panelColor();
        const Picture picture(content());
        size_t checked = 0;
        const auto measure = [&](PangoLayout* layout, GtkWidget* w, int x, int y, const std::string& what) {
            PangoRectangle first;
            pango_layout_index_to_pos(layout, 0, &first);
            graphene_point_t at{};  // Of what is inside of the padding, where the text is
            const graphene_point_t none{};
            EXPECT_TRUE(gtk_widget_compute_point(w, content(), &none, &at));
            const int left = static_cast<int>(at.x) + x;
            const int top = static_cast<int>(at.y) + y;
            const Rgb behind = picture.at(left - 3, top + PANGO_PIXELS(first.y + first.height / 2), panel);
            // The strongest pixel of the first letter: the middle of a digit may be a hole
            double strongest = 0;
            for (int i = PANGO_PIXELS(first.x); i < PANGO_PIXELS(first.x + first.width); ++i) {
                for (int j = PANGO_PIXELS(first.y); j < PANGO_PIXELS(first.y + first.height); ++j) {
                    strongest = std::max(strongest, contrast(picture.at(left + i, top + j, panel), behind));
                }
            }
            EXPECT_GE(strongest, 4.5) << what;
            ++checked;
        };
        std::function<void(GtkWidget*, const std::string&)> visit = [&](GtkWidget* w, const std::string& in) {
            if (!gtk_widget_get_mapped(w) || !gtk_widget_get_child_visible(w)) {
                return;
            }
            const std::string key = keyOf(w) ? keyOf(w) : in;
            int x = 0, y = 0;
            if (GTK_IS_LABEL(w) && std::string(gtk_label_get_text(GTK_LABEL(w))).starts_with("\u2588")) {
                gtk_label_get_layout_offsets(GTK_LABEL(w), &x, &y);
                measure(gtk_label_get_layout(GTK_LABEL(w)), w, x, y, key + " label");
            } else if (GTK_IS_TEXT(w) || GTK_IS_TEXT_VIEW(w)) {
                const bool text = GTK_IS_TEXT(w);
                PangoLayout* layout =
                        gtk_widget_create_pango_layout(w, text ? gtk_editable_get_text(GTK_EDITABLE(w)) : "\u2588");
                int high = 0;
                pango_layout_get_pixel_size(layout, nullptr, &high);
                measure(layout, w, 0, text ? (gtk_widget_get_height(w) - high) / 2 : 0, key + " typed");
                g_object_unref(layout);
            }
            for (GtkWidget* c = gtk_widget_get_first_child(w); c; c = gtk_widget_get_next_sibling(c)) {
                visit(c, key);
            }
        };
        visit(content(), "");
        EXPECT_GT(checked, 100U);
        expectOutlines(dark ? "dark" : "light");
        xoj::blocks::showColors(dark, true);
        runMainLoop(200);
        expectOutlines("high contrast");
        xoj::blocks::showColors(dark, false);
        runMainLoop(200);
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

/// The panel gets wider while it is open: a tag gets the room which it needs now
TEST_F(PluginColors, aTagKeepsItsLineWhenThePanelGetsWider) {
    startWith(withBlocks(R"LUA(
set{ align = 'start',
  { kind = 'label', id = 't', background = 'red', padding = '2xl', text = 'Two words' },
  { kind = 'label', id = 'own', background = '#123456', padding = 'xl', text = 'Two words' },
  { kind = 'row', id = 'r', align = 'start', { kind = 'label', id = 'inrow', background = 'red', padding = 'xl', text = 'Two words' } } }
)LUA"));
    const std::vector<std::string> KEYS = {"label t", "label own", "label inrow"};
    const auto lines = [&](const std::string& k) {
        return pango_layout_get_line_count(gtk_label_get_layout(GTK_LABEL(seen(k))));
    };
    for (const int width: {200, 300, 200, 300}) {
        setWidth(width);
        settle();
        for (const auto& k: KEYS) {
            EXPECT_EQ(int(boundsIn(seen(k), block(k)).origin.x), width < 220    ? 16 :
                                                                 k == "label t" ? 32 :
                                                                                  24)
                    << width << " " << k;
            GtkWidget* l = seen(k);
            int ph = 0;
            pango_layout_get_pixel_size(gtk_label_get_layout(GTK_LABEL(l)), nullptr, &ph);
            EXPECT_EQ(lines(k), 1) << width << " " << k;
            EXPECT_GE(gtk_widget_get_height(l), ph) << width << " " << k;
        }
    }
}

/// A tag beside something higher stays a tag
TEST_F(PluginColors, aTagInARowIsAsHighAsItsText) {
    startWith(withBlocks(R"LUA(
set{
  { kind = 'label', id = 'alone', background = 'orange', padding = 'sm', size = 'sm', text = 'Tag' },
  { kind = 'row', id = 'r1', align = 'start',
    { kind = 'label', id = 'button', background = 'orange', padding = 'sm', size = 'sm', text = 'Tag' },
    { kind = 'button', id = 'b', label = 'Go', run = print } },
  { kind = 'row', id = 'r2', align = 'start',
    { kind = 'label', id = 'text', background = 'orange', padding = 'sm', size = 'sm', text = 'Tag' },
    { kind = 'label', id = 'long', text = 'Many words which take a good number of lines beside the tag, as any title of a chapter does, and even more words' } } }
)LUA"));
    setWidth(300);
    settle();
    const int alone = gtk_widget_get_height(block("label alone"));
    for (const char* k: {"label button", "label text"}) {
        EXPECT_NEAR(gtk_widget_get_height(block(k)), alone, 2) << k;
    }
}

/// What the app draws inside of a column with a background: an empty list and a button of danger
TEST_F(PluginColors, otherBlocksOnABackgroundCanBeRead) {
    startWith(withBlocks(R"LUA(
local all = { gap = 'xs' }
local function inside(on)
    return { kind = 'list', id = 'l.' .. on, rows = {}, empty = BLOCK },
           { kind = 'button', id = 'd.' .. on, label = BLOCK, style = 'danger', run = print },
           { kind = 'button', id = 'n.' .. on, label = BLOCK, run = print }
end
for _, hue in ipairs(HUES) do
    local c = { inside(hue) }
    c.kind, c.id, c.background, c.gap = 'column', 'on.' .. hue, hue, 'xs'
    all[#all + 1] = c
end
local a, b, c = inside('panel')
all[#all + 1], all[#all + 2], all[#all + 3] = a, b, c
set(all)
)LUA"));
    for (const bool dark: {false, true}) {
        theme(dark);
        const Rgb panel = panelColor();
        const Picture picture(content());
        std::vector<std::string> on = HUES;
        on.push_back("panel");
        for (const auto& hue: on) {
            for (const std::string kind: {"list l.", "button d.", "button n."}) {
                GtkWidget* holder = block(kind + hue);
                GtkWidget* l = holder ? findWidget(holder,
                                                   [](GtkWidget* w) {
                                                       return GTK_IS_LABEL(w) && gtk_widget_get_mapped(w) &&
                                                              *gtk_label_get_text(GTK_LABEL(w));
                                                   }) :
                                        nullptr;
                if (!l) {
                    ADD_FAILURE() << kind << hue;
                    continue;
                }
                int x = 0, y = 0;
                gtk_label_get_layout_offsets(GTK_LABEL(l), &x, &y);
                PangoRectangle first;
                pango_layout_index_to_pos(gtk_label_get_layout(GTK_LABEL(l)), 0, &first);
                auto b = boundsIn(l, content());
                // Without the padding of the label itself
                const graphene_point_t zero{0, 0};
                EXPECT_TRUE(gtk_widget_compute_point(l, content(), &zero, &b.origin));
                const int cx = int(b.origin.x) + x + PANGO_PIXELS(first.x + first.width / 2);
                const int cy = int(b.origin.y) + y + PANGO_PIXELS(first.y + first.height / 2);
                const double c = contrast(picture.at(cx, cy, panel), picture.at(int(b.origin.x) + x - 4, cy, panel));
                EXPECT_GE(c, 4.5) << (dark ? "dark " : "light ") << kind << hue;
            }
        }
    }
}

/// The same for the room inside of a row and a column, there and back
TEST_F(PluginColors, theRoomOfABoxFollowsTheWidthOfThePanel) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'column', id = 'c', padding = '2xl', { kind = 'label', id = 'in', text = 'In' } },
     { kind = 'row', id = 'r', padding = 'xl', { kind = 'label', id = 'inr', text = 'In' } },
     { kind = 'column', id = 'outer', { kind = 'row', id = 'deep', padding = '2xl',
         { kind = 'label', id = 'tag', background = 'red', padding = '2xl', text = 'In' } } },
     -- As wide as what is in it, so a new width of the panel does not make GTK ask it again
     { kind = 'row', id = 'beside', align = 'start', { kind = 'column', id = 'small', padding = '2xl',
         { kind = 'label', id = 'ins', text = 'In' } } } }
)LUA"));
    for (const int width: {300, 180, 300, 180}) {
        SCOPED_TRACE(width);
        setWidth(width);
        settle();
        const auto x = [this](const std::string& outer, const std::string& inner) {
            return static_cast<int>(boundsIn(block(inner), block(outer)).origin.x);
        };
        EXPECT_EQ(x("column c", "label in"), width < 220 ? 16 : 32);
        EXPECT_EQ(x("row r", "label inr"), width < 220 ? 16 : 24);
        EXPECT_EQ(x("row deep", "label tag"), width < 220 ? 16 : 32);
        EXPECT_EQ(x("column small", "label ins"), width < 220 ? 16 : 32);
        EXPECT_NEAR(gtk_widget_get_width(block("column small")),
                    gtk_widget_get_width(block("label ins")) + 2 * (width < 220 ? 16 : 32), 1);
        EXPECT_EQ(static_cast<int>(boundsIn(seen("label tag"), block("label tag")).origin.x), width < 220 ? 16 : 32);
    }
}

/// The line under a list which cannot show all of its rows
TEST_F(PluginColors, theRestOfAListOnABackgroundCanBeRead) {
    startWith(withBlocks(R"LUA(
local rows = {}
for i = 1, 10001 do rows[i] = { id = i, label = 'Row' } end
set{ { kind = 'column', id = 'c', background = 'red', { kind = 'list', id = 'l', rows = rows } } }
)LUA"));
    for (const bool dark: {false, true}) {
        SCOPED_TRACE(dark ? "dark" : "light");
        theme(dark);
        GtkWidget* rest = findWidget(block("list l"), [](GtkWidget* w) {
            return GTK_IS_LABEL(w) && gtk_widget_get_mapped(w) && gtk_widget_has_css_class(w, "caption");
        });
        ASSERT_TRUE(rest);
        // Its own letters are too thin to take a pixel of: a full block in its place, in the same color
        gtk_label_set_text(GTK_LABEL(rest), "\u2588\u2588");
        settle();
        GtkWidget* c = block("column c");
        const Picture picture(c);
        const auto at = boundsIn(rest, c);
        PangoRectangle first;
        pango_layout_index_to_pos(gtk_label_get_layout(GTK_LABEL(rest)), 0, &first);
        int x = 0, y = 0;
        gtk_label_get_layout_offsets(GTK_LABEL(rest), &x, &y);
        const Rgb behind = picture.at(4, gtk_widget_get_height(c) / 2);
        const Rgb text =
                picture.at(static_cast<int>(at.origin.x) + x + PANGO_PIXELS(first.x + first.width / 2),
                           static_cast<int>(at.origin.y) + y + PANGO_PIXELS(first.y + first.height / 2), behind);
        EXPECT_GE(contrast(text, behind), 4.5);
    }
}

/// A mark can be seen, and what is marked can still be read, on any color of one's own
TEST_F(PluginColors, markedTextOnAColorOfOnesOwn) {
    startWith(withBlocks(R"LUA(
local all = { gap = 'xs' }
local colors = { '#ff0000', '#767676', '#1a5fb4', '#3584e4', '#ffffff', '#f9f06b', '#444444', '#000000' }
for i, c in ipairs(colors) do
    all[i] = { kind = 'label', id = 'm' .. i, background = c, text = BLOCK .. '   ' .. BLOCK }
end
set(all)
)LUA"));
    for (const bool dark: {false, true}) {
        theme(dark);
        for (int i = 1; i <= 8; ++i) {
            SCOPED_TRACE(std::string(dark ? "dark " : "light ") + std::to_string(i));
            GtkWidget* l = seen("label m" + std::to_string(i));
            ASSERT_TRUE(l);
            gtk_widget_set_focusable(l, true);
            gtk_widget_grab_focus(l);
            gtk_label_select_region(GTK_LABEL(l), 0, 5);
            settle();
            PangoRectangle a, gap;
            pango_layout_index_to_pos(gtk_label_get_layout(GTK_LABEL(l)), 0, &a);
            pango_layout_index_to_pos(gtk_label_get_layout(GTK_LABEL(l)), 7, &gap);  // A space, marked too
            int x = 0, y = 0;
            gtk_label_get_layout_offsets(GTK_LABEL(l), &x, &y);
            GtkWidget* holder = block("label m" + std::to_string(i));
            const Picture picture(holder);
            const auto b = boundsIn(l, holder);
            const int ox = static_cast<int>(b.origin.x) + x;
            const int cy = static_cast<int>(b.origin.y) + y + PANGO_PIXELS(a.y + a.height / 2);
            const Rgb text = picture.at(ox + PANGO_PIXELS(a.x + a.width / 2), cy);
            const Rgb mark = picture.at(ox + PANGO_PIXELS(gap.x + gap.width / 2), cy);
            const Rgb behind = picture.at(4, cy);
            EXPECT_GE(contrast(text, mark), 4.5);
            // Seen as another color
            EXPECT_GE(std::max({std::abs(mark.r - behind.r), std::abs(mark.g - behind.g), std::abs(mark.b - behind.b)}),
                      25.0 / 255);
        }
    }
}

/// The theme changes while another tab is shown, and text of 150 % at 180 px is not cut
TEST_F(PluginColors, hiddenPanelAndLargeText) {
    startWith(withBlocks(R"LUA(
q = xoj.panels.add{ id = 'q', label = 'Other', icon = 'view-list-symbolic' }
q:setContent{ { kind = 'label', text = 'Other' } }
set{ { kind = 'column', id = 'c', background = 'red', { kind = 'label', id = 'a', size = '3xl', text = 'Photosynthesis is long' } },
     { kind = 'label', id = 'own', size = '3xl', background = '#123456', padding = '2xl', text = 'Photosynthesis is long' },
     { kind = 'label', id = 'hand', font = 'hand', size = '2xl', bold = true, background = 'red', padding = '2xl', text = 'Photosynthesis is long' } }
cmd('gone', function() set{} end)
)LUA"));
    theme(false);
    openPanel("calltest.q");
    theme(true);
    openPanel("calltest.p");
    GtkWidget* c = block("column c");
    EXPECT_NEAR(Picture(c).at(4, gtk_widget_get_height(c) / 2).r * 255, 0x66, 1.5);
    int dpi = 0;
    g_object_get(gtk_settings_get_default(), "gtk-xft-dpi", &dpi, nullptr);
    g_object_set(gtk_settings_get_default(), "gtk-xft-dpi", 96 * 1024 * 3 / 2, nullptr);
    setWidth(180);
    settle();
    for (const char* k: {"label a", "label own", "label hand"}) {
        GtkWidget* l = seen(k);
        int w = 0, h = 0;
        pango_layout_get_pixel_size(gtk_label_get_layout(GTK_LABEL(l)), &w, &h);
        EXPECT_GE(gtk_widget_get_height(l), h) << k;
        EXPECT_GE(gtk_widget_get_width(l), w) << k;
    }
    g_object_set(gtk_settings_get_default(), "gtk-xft-dpi", dpi, nullptr);
    int gone = 0;
    for (const char* k: {"column c", "label own", "label hand"}) {
        g_object_weak_ref(G_OBJECT(block(k)), +[](gpointer d, GObject*) { ++*static_cast<int*>(d); }, &gone);
    }
    run("gone");
    EXPECT_EQ(gone, 3);
}

}  // namespace

#endif
