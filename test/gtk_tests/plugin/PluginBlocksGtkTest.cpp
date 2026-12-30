/*
 * Xournal++
 *
 * panel:setContent: the blocks of a panel of a plugin
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../gui/SidebarGtkFixture.h"  // for PoisonFreedMemory
#include "control/settings/Settings.h"

#include "PanelDriver.h"

#ifdef ENABLE_PLUGINS

using xoj::test::runMainLoop;

namespace {

/// The panel `p`, `set(content)`, and commands for what a test wants to do later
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
)LUA" + rest;
}

/// A block of the panel as it is on screen
struct Shown {
    std::string key;  ///< "kind id"
    int depth;        ///< Below the content
    GtkWidget* widget;
};

class PluginBlocks: public PanelTest {
protected:
    static const char* keyOf(GtkWidget* w) {
        return static_cast<const char*>(g_object_get_data(G_OBJECT(w), "xoj-block"));
    }

    /// The content itself, or nullptr
    GtkWidget* content() const {
        return findWidget(GTK_WIDGET(gtkWindow()), [](GtkWidget* w) {
            return keyOf(w) && std::string(keyOf(w)) == "column " && gtk_widget_get_mapped(w);
        });
    }
    /// In the order of the widgets
    std::vector<Shown> shownBlocks() const {
        std::vector<Shown> found;
        const std::function<void(GtkWidget*, int)> visit = [&](GtkWidget* w, int depth) {
            if (const char* key = keyOf(w)) {
                if (depth > 0) {
                    found.push_back({key, depth, w});
                }
                ++depth;
            }
            for (GtkWidget* c = gtk_widget_get_first_child(w); c; c = gtk_widget_get_next_sibling(c)) {
                visit(c, depth);
            }
        };
        if (GtkWidget* root = content()) {
            visit(root, 0);
        }
        return found;
    }
    GtkWidget* block(const std::string& key) const {
        for (const Shown& s: shownBlocks()) {
            if (s.key == key) {
                return s.widget;
            }
        }
        return nullptr;
    }
    /// The visible label with this text
    GtkWidget* text(const std::string& wanted) const { return label(wanted); }
    /// The key controller of the view in this phase
    GtkEventController* keysOfView(GtkPropagationPhase phase) const {
        GtkEventController* found = nullptr;
        GListModel* all = gtk_widget_observe_controllers(gtk_widget_get_parent(content()));
        for (guint i = 0; i < g_list_model_get_n_items(all); ++i) {
            auto* c = static_cast<GtkEventController*>(g_list_model_get_item(all, i));
            if (GTK_IS_EVENT_CONTROLLER_KEY(c) && gtk_event_controller_get_propagation_phase(c) == phase) {
                found = c;
            }
            g_object_unref(c);
        }
        g_object_unref(all);
        EXPECT_TRUE(found);
        return found;
    }
    GtkWidget* button(const std::string& caption) const {
        return findWidget(GTK_WIDGET(gtkWindow()), [&](GtkWidget* w) {
            if (!GTK_IS_BUTTON(w) || !keyOf(w) || !gtk_widget_get_mapped(w)) {
                return false;
            }
            return findWidget(w, [&](GtkWidget* c) {
                       return GTK_IS_LABEL(c) && gtk_label_get_text(GTK_LABEL(c)) == caption;
                   }) != nullptr;
        });
    }
    /// A new button takes no click at once
    static void letButtonsAge() { runMainLoop(350); }
    void click(const std::string& caption) {
        GtkWidget* b = button(caption);
        ASSERT_TRUE(b) << caption;
        g_signal_emit_by_name(b, "clicked");
        settle();
    }
    /// Where the widget is inside of the content
    graphene_rect_t boundsOf(GtkWidget* w) const {
        graphene_rect_t bounds{};
        EXPECT_TRUE(w && gtk_widget_compute_bounds(w, content(), &bounds));
        return bounds;
    }
    std::string focusedKey() const {
        for (GtkWidget* w = gtk_window_get_focus(gtkWindow()); w; w = gtk_widget_get_parent(w)) {
            if (keyOf(w)) {
                return keyOf(w);
            }
        }
        return {};
    }
    void setWidth(int width) {
        control->getSettings()->setSidebarWidth(width);
        window->updateScrollbarSidebarPosition();
        runMainLoop(250);
    }
    /// The blocks and their labels stay inside of the panel
    void expectInside() {
        GtkWidget* root = content();
        ASSERT_TRUE(root);
        const float width = static_cast<float>(gtk_widget_get_width(root));
        std::function<void(GtkWidget*)> visit = [&](GtkWidget* w) {
            if ((keyOf(w) || GTK_IS_LABEL(w)) && gtk_widget_get_mapped(w)) {
                const auto b = boundsOf(w);
                EXPECT_GE(b.origin.x, -0.5F) << (keyOf(w) ? keyOf(w) : gtk_label_get_text(GTK_LABEL(w)));
                EXPECT_LE(b.origin.x + b.size.width, width + 0.5F)
                        << (keyOf(w) ? keyOf(w) : gtk_label_get_text(GTK_LABEL(w)));
            }
            for (GtkWidget* c = gtk_widget_get_first_child(w); c; c = gtk_widget_get_next_sibling(c)) {
                visit(c);
            }
        };
        visit(root);
    }
};

TEST_F(PluginBlocks, showsTheBlocksInTheirOrder) {
    startWith(withBlocks(R"LUA(
set{
    { kind = 'label', style = 'heading', text = 'Graph' },
    { kind = 'label', text = 17 },
    { kind = 'row', id = 'r',
      { kind = 'button', id = 'add', label = 'Add', run = function() end },
      { kind = 'button', id = 'icon', label = 'Gone', icon = 'list-add-symbolic', run = function() end } },
    { kind = 'column', id = 'c', { kind = 'label', id = 'in', text = 'Inside' } },
    { kind = 'space' },
    { kind = 'list', id = 'l', label = 'Formulas', rows = { { id = 1, label = 'sin' } } },
}
)LUA"));
    Lines keys;
    for (const Shown& s: shownBlocks()) {
        keys.push_back(std::to_string(s.depth) + " " + s.key);
    }
    EXPECT_EQ(keys, (Lines{"1 label /0", "1 label /1", "1 row r", "2 button add", "2 button icon", "1 column c",
                           "2 label in", "1 space /4", "1 list l"}));
    EXPECT_TRUE(text("Graph"));
    EXPECT_TRUE(text("17"));
    EXPECT_TRUE(button("Add"));
    GtkWidget* icon = block("button icon");
    ASSERT_TRUE(icon);
    EXPECT_STREQ(gtk_widget_get_tooltip_text(icon), "Gone");
    EXPECT_EQ(rows(), Lines{"sin"});
    EXPECT_LT(boundsOf(text("Graph")).origin.y, boundsOf(button("Add")).origin.y);
}

TEST_F(PluginBlocks, errorsNameThePlaceAndChangeNothing) {
    // What is given, and a part of the message
    const std::vector<std::pair<std::string, std::string>> WRONG = {
            {"5", "Panel:setContent: the content must be a table"},
            {"{ x = 1 }", "Panel:setContent: the content has no option \"x\""},
            {"{ [3] = {} }", "Panel:setContent: the blocks must have the keys 1, 2, 3 and so on"},
            {"{ gap = 'small' }", "Panel:setContent: gap = \"small\": use none, xs, sm, md, lg, xl or 2xl"},
            {"{ padding = 3 }", "Panel:setContent: \"padding\" must be a text"},
            {"{ align = 'left' }", "align = \"left\": use start, center, end or fill"},
            {"{ 5 }", "Panel:setContent: block 1: a block is a table"},
            {"{ {} }", "block 1: needs a \"kind\": use label, button, row, column, space or list"},
            {"{ { kind = 'text' } }", "block 1: unknown kind \"text\": use label, button, row, column, space or list"},
            {"{ { kind = 'label' } }", "block 1: a label needs \"text\""},
            {"{ { kind = 'label', text = {} } }", "block 1: \"text\" must be a text"},
            {"{ { kind = 'label', text = 'a', txt = 1 } }", "block 1: a label has no option \"txt\""},
            {"{ { kind = 'button', id = 'send', txt = 'a' } }", "block 1 (\"send\"): a button has no option \"txt\""},
            {"{ { kind = 'button', id = 'send', label = 'a' } }", "block 1 (\"send\"): a button needs \"run\""},
            {"{ { kind = 'button', label = 'a', run = 1 } }", "block 1: \"run\" must be a function"},
            {"{ { kind = 'button', run = print } }", "block 1: a button needs \"label\""},
            {"{ { kind = 'button', label = 'a', run = print, enabled = 'no' } }",
             "block 1: \"enabled\" must be true or false"},
            {"{ { kind = 'button', label = 'a', run = print, style = 'x' } }", "style = \"x\": use primary or danger"},
            {"{ { kind = 'button', label = 'a', run = print, icon = 'no/such' } }",
             "block 1: \"icon\" is the name of an icon, or an image"},
            {"{ { kind = 'label', text = 'a', bold = 1 } }", "block 1: \"bold\" must be true or false"},
            {"{ { kind = 'label', text = 'a', size = 'huge' } }",
             "size = \"huge\": use xs, sm, md, lg, xl, 2xl or 3xl"},
            {"{ { kind = 'label', text = 'a', style = 'accent' } }",
             "style = \"accent\": use heading, dimmed, success, warning or error"},
            {"{ { kind = 'column', grow = 1 } }", "block 1: \"grow\" must be true or false"},
            {"{ { kind = 'label', text = 'a', id = 'a b' } }",
             "block 1: the id \"a b\" has other characters than letters, digits, \"-\", \"_\" and \".\""},
            {"{ { kind = 'label', text = 'a', id = {} } }", "block 1: \"id\" must be a text or a whole number"},
            {"{ { kind = 'label', text = 'a', id = 'a' }, { kind = 'row', { kind = 'label', text = 'b', id = 'a' } } }",
             "block 2, 1 (\"a\"): there is another block with this id"},
            {"{ { kind = 'row', { kind = 'list', id = 'l' } } }", "block 1, 1 (\"l\"): a list cannot be in a row"},
            {"{ { kind = 'row', s, s, s, s, s, s, s, s, s } }", "block 1: a row has at most 8 blocks"},
            {"{ deep(5) }", "block 1, 1, 1, 1, 1: rows and columns stand in each other at most 4 deep"},
            {"{ { kind = 'list' } }", "block 1: a list needs an \"id\""},
            {"{ { kind = 'list', id = 'l', rows = 1 } }", "block 1 (\"l\"): \"rows\" must be a list"},
            {"{ { kind = 'list', id = 'l', rows = { { id = 1 } } } }", "block 1 (\"l\"): row 1 (1): needs a \"label\""},
            {"{ { kind = 'list', id = 'l', rows = { { id = 1, label = 'a', checked = true } } } }",
             "block 1 (\"l\"): row 1 (1): \"checked\" needs the function \"toggle\""},
            {"{ { kind = 'list', id = 'l', rows = { { id = 1, label = 'a' }, { id = 1, label = 'b' } } } }",
             "block 1 (\"l\"): row 2 (1): this id is there twice"},
            {"{ { kind = 'list', id = 'l', empty = {} } }", "block 1 (\"l\"): \"empty\" must be a text"},
    };
    std::string script = R"LUA(
s = { kind = 'space' }
function deep(n) if n == 1 then return { kind = 'column' } end return { kind = 'column', deep(n - 1) } end
set{ { kind = 'label', text = 'Kept' } }
)LUA";
    for (const auto& [given, message]: WRONG) {
        script += "try(" + given + ")\n";
    }
    startWith(withBlocks(script));
    const Lines messages = output();
    ASSERT_EQ(messages.size(), WRONG.size());
    for (size_t i = 0; i < WRONG.size(); ++i) {
        EXPECT_NE(messages[i].find(WRONG[i].second), std::string::npos)
                << WRONG[i].first << "\n  said: " << messages[i];
    }
    EXPECT_TRUE(text("Kept"));
    EXPECT_EQ(shownBlocks().size(), 1U);
}

TEST_F(PluginBlocks, whatIsTooMuchIsCut) {
    startWith(withBlocks(R"LUA(
local blocks = {}
for i = 1, 250 do blocks[i] = { kind = 'space' } end
blocks[1] = { kind = 'label', text = ('a'):rep(20000) }
blocks[2] = { kind = 'button', label = ('b'):rep(300), run = print }
set(blocks)
)LUA"));
    EXPECT_EQ(shownBlocks().size(), 201U) << "and the line which says so";
    EXPECT_TRUE(text("50 more are not shown"));
    EXPECT_TRUE(text(std::string(10000, 'a') + "…"));
    EXPECT_TRUE(button(std::string(200, 'b') + "…"));
}

TEST_F(PluginBlocks, aButtonCallsTheNewestFunction) {
    startWith(withBlocks(R"LUA(
function make(n)
    set{ { kind = 'button', id = 'b', label = 'Go', run = function(values) report('run ' .. n .. ' ' .. tostring(next(values) == nil)) end } }
end
make(1)
cmd('fresh', function()
    set{ { kind = 'button', id = 'b', label = 'Go', run = function(values) report('run 1 ' .. tostring(next(values) == nil)) end },
         { kind = 'button', id = 'f', label = 'Fresh', run = function() report('fresh') end } }
end)
cmd('two', function() make(2) end)
cmd('off', function()
    set{ { kind = 'button', id = 'b', label = 'Go', enabled = false, run = function() report('run off') end } }
end)
)LUA"));
    letButtonsAge();
    // A further button, clicked right away
    ASSERT_TRUE(control->getCommands().run("calltest.fresh"));
    runMainLoop(30);
    g_signal_emit_by_name(button("Fresh"), "clicked");
    settle();
    EXPECT_EQ(output(), Lines{}) << "a new button takes no click for a moment";
    click("Go");
    EXPECT_EQ(output(), Lines{"run 1 true"});
    run("two");
    click("Go");
    EXPECT_EQ(output(), (Lines{"run 1 true", "run 2 true"}));
    run("off");
    EXPECT_FALSE(gtk_widget_get_sensitive(button("Go")));
}

/// Held keys repeat themselves, and the next button must not be pressed by that
TEST_F(PluginBlocks, aKeyWhichRepeatsItselfRunsNothing) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'button', label = 'Go', run = function() report('run') end } }
)LUA"));
    letButtonsAge();
    gtk_widget_grab_focus(button("Go"));
    GtkEventController* keys = keysOfView(GTK_PHASE_CAPTURE);
    ASSERT_TRUE(keys);
    const auto press = [keys](guint key) {
        gboolean used = false;
        g_signal_emit_by_name(keys, "key-pressed", key, 0U, GdkModifierType(0), &used);
        return used;
    };
    EXPECT_FALSE(press(GDK_KEY_Return)) << "the first press is for the button";
    EXPECT_TRUE(press(GDK_KEY_Return));
    EXPECT_TRUE(press(GDK_KEY_Return));
    g_signal_emit_by_name(keys, "key-released", GDK_KEY_Return, 0U, GdkModifierType(0));
    EXPECT_FALSE(press(GDK_KEY_Return));
    EXPECT_FALSE(press(GDK_KEY_a)) << "no key which presses a button";
    EXPECT_FALSE(press(GDK_KEY_a));
}

/// After each step the widgets and the keyboard are those of the last content
TEST_F(PluginBlocks, comparesRandomContentsById) {
    startWith(withBlocks(R"LUA(
local ids, spec = {}, {}
local function make(depth, inRow)
    -- A list cannot stand anywhere inside of a row
    local kinds = { 'label', 'button', 'space' }
    if not inRow then kinds[#kinds + 1] = 'list' end
    if depth < 3 then kinds[#kinds + 1] = 'row' kinds[#kinds + 1] = 'column' end
    local kind = kinds[math.random(#kinds)]
    if #ids == 0 then return nil end
    local id = table.remove(ids, math.random(#ids))
    local block = { kind = kind, id = id }
    spec[#spec + 1] = depth .. ' ' .. kind .. ' ' .. id
    if kind == 'label' then block.text = 'Label ' .. id
    elseif kind == 'button' then block.label, block.run = 'B' .. id, print
    elseif kind == 'list' then block.rows = { { id = 1, label = 'Row ' .. id } }
    elseif kind == 'row' or kind == 'column' then
        for _ = 1, math.random(0, 3) do
            local child = make(depth + 1, inRow or kind == 'row')
            if child then block[#block + 1] = child end
        end
    end
    return block
end
cmd('step', function()
    ids, spec = {}, {}
    for i = 1, 14 do ids[i] = 'n' .. i end
    local blocks = {}
    for _ = 1, math.random(0, 6) do
        local block = make(1, false)
        if block then blocks[#blocks + 1] = block end
    end
    set(blocks)
    report(table.concat(spec, ';'))
end)
math.randomseed(7)
)LUA"));
    std::map<std::string, std::pair<xoj::util::WidgetSPtr, std::string>> before;  // key -> widget, its parent
    std::string focused;
    size_t heard = output().size();
    for (int step = 0; step < 60; ++step) {
        SCOPED_TRACE(step);
        run("step");
        const Lines said = output();
        ASSERT_EQ(said.size(), ++heard);
        const std::vector<Shown> shown = shownBlocks();
        std::string is;
        std::vector<std::string> parents(1, "");
        std::map<std::string, std::pair<xoj::util::WidgetSPtr, std::string>> now;
        for (const Shown& s: shown) {
            is += (is.empty() ? "" : ";") + std::to_string(s.depth) + " " + s.key;
            parents.resize(static_cast<size_t>(s.depth));
            now[s.key] = {xoj::util::WidgetSPtr(s.widget, xoj::util::ref), parents.back()};
            parents.push_back(s.key);
        }
        ASSERT_EQ(is, said.back());
        for (const auto& [key, entry]: before) {
            if (const auto same = now.find(key); same != now.end()) {
                EXPECT_EQ(same->second.first.get(), entry.first.get()) << key;
            }
        }
        if (!focused.empty() && now.contains(focused) && before[focused].second == now[focused].second) {
            EXPECT_EQ(focusedKey(), focused);
        } else if (!focused.empty()) {
            const bool any = std::any_of(shown.begin(), shown.end(), [](const Shown& s) {
                return s.key.starts_with("button ") || s.key.starts_with("list ");
            });
            EXPECT_EQ(gtk_window_get_focus(gtkWindow()) == xournal->getWidget(), !any) << "lost " << focused;
        }
        // The keyboard goes onto a button or a list, if there is one
        std::vector<Shown> can;
        std::copy_if(shown.begin(), shown.end(), std::back_inserter(can),
                     [](const Shown& s) { return s.key.starts_with("button ") || s.key.starts_with("list "); });
        focused.clear();
        if (!can.empty()) {
            const Shown& one = can[static_cast<size_t>(step) % can.size()];
            gtk_widget_child_focus(one.widget, GTK_DIR_TAB_FORWARD) || gtk_widget_grab_focus(one.widget);
            settle();
            ASSERT_EQ(focusedKey(), one.key);
            focused = one.key;
        }
        before = std::move(now);
    }
}

TEST_F(PluginBlocks, theKeyboardStaysInThePanelWhenItsBlockGoes) {
    startWith(withBlocks(R"LUA(
local function b(id) return { kind = 'button', id = id, label = id, run = print } end
set{ b('one'), b('two') }
cmd('without', function() set{ { kind = 'label', text = 'x' }, b('two') } end)
cmd('nothing', function() set{ { kind = 'label', text = 'only text' } } end)
)LUA"));
    gtk_widget_grab_focus(button("one"));
    run("without");
    EXPECT_EQ(focusedKey(), "button two") << "never the page";
    run("nothing");
    EXPECT_EQ(gtk_window_get_focus(gtkWindow()), xournal->getWidget()) << "there is nothing else";
}

TEST_F(PluginBlocks, escapeLeavesThePanel) {
    startWith(withBlocks("set{ { kind = 'button', label = 'Go', run = print } }"));
    gtk_widget_grab_focus(button("Go"));
    GtkEventController* keys = keysOfView(GTK_PHASE_BUBBLE);
    ASSERT_TRUE(keys);
    gboolean used = false;
    g_signal_emit_by_name(keys, "key-pressed", GDK_KEY_Escape, 0U, GdkModifierType(0), &used);
    EXPECT_TRUE(used);
    EXPECT_EQ(gtk_window_get_focus(gtkWindow()), xournal->getWidget());
}

TEST_F(PluginBlocks, aCallbackMaySetTheContentOrTakeThePanelAway) {
    const xoj::sidebar_test::PoisonFreedMemory poison;
    startWith(withBlocks(R"LUA(
local function gone() p:remove() report('removed') end
local function again() set{ { kind = 'button', label = 'Away', run = gone } } report('set') end
set{ { kind = 'button', label = 'Again', run = again } }
)LUA"));
    letButtonsAge();
    click("Again");
    EXPECT_EQ(output(), Lines{"set"});
    letButtonsAge();
    click("Away");
    EXPECT_EQ(output(), (Lines{"set", "removed"}));
    EXPECT_FALSE(content());
}

TEST_F(PluginBlocks, thePluginIsSwitchedOffWhileThePanelIsShown) {
    const xoj::sidebar_test::PoisonFreedMemory poison;
    startWith(withBlocks("set{ { kind = 'button', label = 'Go', run = function() report('run') end },\n"
                         "     { kind = 'list', id = 'l', rows = { { id = 1, label = 'One' } } } }"));
    letButtonsAge();
    for (int i = 0; i < 2; ++i) {
        g_signal_emit_by_name(button("Go"), "clicked");
        plugins().setOn("calltest", false);
        settle();
        EXPECT_FALSE(content());
        plugins().setOn("calltest", true);
        settle();
        openPanel();
        ASSERT_TRUE(button("Go"));
        letButtonsAge();
    }
    EXPECT_EQ(output(), Lines{});
}

/// Also at the narrowest width, with long words and large text
TEST_F(PluginBlocks, nothingMakesThePanelWider) {
    startWith(withBlocks(R"LUA(
local function b(label) return { kind = 'button', label = label, run = print } end
set{
    { kind = 'label', style = 'heading', text = 'Donaudampfschifffahrtsgesellschaftskapitaensmuetze' },
    { kind = 'label', size = '3xl', text = 'Photosynthesis' },
    { kind = 'label', size = 'xs', text = 'A longer sentence which has to wrap at every width that there is' },
    { kind = 'row', b('Again'), b('Hard'), b('Good'), b('Easy') },
    { kind = 'row', { kind = 'label', text = 'Name of a thing which is long' }, b('Button') },
    { kind = 'column', padding = '2xl', { kind = 'row', b('Unbelievablyverylongword'), b('x') } },
    { kind = 'list', id = 'l', rows = { { id = 1, label = 'Supercalifragilisticexpialidociousness', suffix = '12' } } },
}
)LUA"));
    const auto settings = gtk_settings_get_default();
    int dpi = 0;
    g_object_get(settings, "gtk-xft-dpi", &dpi, nullptr);
    for (const int textDpi: {96, 144}) {
        g_object_set(settings, "gtk-xft-dpi", textDpi * 1024, nullptr);
        for (const int width: {180, 240, 320}) {
            SCOPED_TRACE(std::to_string(width) + " at " + std::to_string(textDpi));
            setWidth(width);
            settle();
            EXPECT_EQ(gtk_widget_get_width(gtk_widget_get_ancestor(content(), GTK_TYPE_SCROLLED_WINDOW)) +
                              (gtk_widget_get_margin_end(gtk_widget_get_ancestor(content(), GTK_TYPE_SCROLLED_WINDOW))),
                      gtk_widget_get_width(window->get("sidebarContents")));
            expectInside();
        }
    }
    g_object_set(settings, "gtk-xft-dpi", dpi, nullptr);
}

TEST_F(PluginBlocks, buttonsAloneStandInEvenLines) {
    startWith(withBlocks(R"LUA(
local function b(label) return { kind = 'button', id = label, label = label, run = print } end
set{ { kind = 'row', id = 'four', b('Again'), b('Hard'), b('Good'), b('Easy') },
     { kind = 'row', id = 'three', b('One'), b('Two'), b('Three') } }
)LUA"));
    const auto perLine = [this](std::initializer_list<const char*> names) {
        std::map<float, int> lines;
        for (const char* name: names) {
            ++lines[boundsOf(button(name)).origin.y];
        }
        std::vector<int> counts;
        for (const auto& [y, n]: lines) {
            counts.push_back(n);
        }
        return counts;
    };
    for (const int width: {180, 240, 320, 420}) {
        setWidth(width);
        settle();
        const auto four = perLine({"Again", "Hard", "Good", "Easy"});
        EXPECT_TRUE(four == std::vector<int>({4}) || four == std::vector<int>({2, 2}) ||
                    four == std::vector<int>({1, 1, 1, 1}))
                << width << ": " << four.size() << " lines";
        const auto three = perLine({"One", "Two", "Three"});
        EXPECT_TRUE(three == std::vector<int>({3}) || three == std::vector<int>({1, 1, 1}))
                << width << ": " << three.size() << " lines";
    }
    setWidth(180);
    settle();
    EXPECT_EQ(perLine({"Again", "Hard", "Good", "Easy"}), std::vector<int>({2, 2}));
}

TEST_F(PluginBlocks, startAndEndTurnWithTheReadingDirection) {
    startWith(withBlocks(R"LUA(
local function b(label) return { kind = 'button', label = label, run = print } end
set{ { kind = 'row', align = 'start', b('First'), b('Second') }, { kind = 'column', align = 'end', b('Last') } }
)LUA"));
    setWidth(400);
    settle();
    const float width = static_cast<float>(gtk_widget_get_width(content()));
    EXPECT_LT(boundsOf(button("First")).origin.x, boundsOf(button("Second")).origin.x);
    EXPECT_GT(boundsOf(button("Last")).origin.x, width / 2);
    gtk_widget_set_default_direction(GTK_TEXT_DIR_RTL);
    gtk_widget_set_direction(content(), GTK_TEXT_DIR_RTL);
    runMainLoop(100);
    EXPECT_GT(boundsOf(button("First")).origin.x, boundsOf(button("Second")).origin.x);
    EXPECT_LT(boundsOf(button("Last")).origin.x, width / 2);
    gtk_widget_set_default_direction(GTK_TEXT_DIR_LTR);
}

/// A large text which would fill the panel takes the next smaller size
TEST_F(PluginBlocks, aLongLargeTextStepsDown) {
    startWith(withBlocks(R"LUA(
set{
    { kind = 'label', id = 'short', size = '3xl', text = 'Hi' },
    { kind = 'label', id = 'word', size = '3xl', text = 'Photosynthesis' },
    { kind = 'label', id = 'long', size = '2xl', text = ('very long sentence '):rep(30) },
}
)LUA"));
    const auto sizeOf = [this](const char* id) -> std::string {
        GtkWidget* shown = findWidget(block(std::string("label ") + id), [](GtkWidget* w) {
            return GTK_IS_LABEL(w) && gtk_widget_get_mapped(w) && gtk_widget_get_child_visible(w);
        });
        for (const char* size: {"3xl", "2xl", "xl", "lg"}) {
            if (shown && gtk_widget_has_css_class(shown, (std::string("blocks-") + size).c_str())) {
                return size;
            }
        }
        return "none";
    };
    setWidth(180);
    settle();
    EXPECT_EQ(sizeOf("short"), "3xl");
    EXPECT_NE(sizeOf("word"), "3xl");
    EXPECT_EQ(sizeOf("long"), "lg");
    setWidth(420);
    settle();
    EXPECT_EQ(sizeOf("word"), "3xl");
}

TEST_F(PluginBlocks, aRowOfAListHasEightPixelsBetweenItsIconAndItsText) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'list', id = 'l', rows = { { id = 1, label = 'sin', icon = 'list-add-symbolic' } } } }
)LUA"));
    GtkWidget* icon =
            findWidget(block("list l"), [](GtkWidget* w) { return GTK_IS_IMAGE(w) && gtk_widget_get_mapped(w); });
    ASSERT_TRUE(icon && text("sin"));
    const auto i = boundsOf(icon);
    EXPECT_NEAR(boundsOf(gtk_widget_get_parent(text("sin"))).origin.x - (i.origin.x + i.size.width), 8.0F, 0.5F);
}

TEST_F(PluginBlocks, setRowsAndTheListOfAContent) {
    startWith(withBlocks(R"LUA(
cmd('content', function()
    set{ { kind = 'label', text = 'Above' }, { kind = 'list', id = 'l', toggle = function(row, on) report('toggle ' .. tostring(on)) end,
          run = function(row) report('run ' .. row.id) p:select(row) report(p.selected.label) end,
          rows = { { id = 'a', label = 'A', checked = false }, { id = 'b', label = 'B' } } } }
end)
cmd('rows', function() p:setRows{ { id = 'z', label = 'Z' } } report(tostring(p.selected)) end)
cmd('none', function() set{ { kind = 'label', text = 'No list' } } report(tostring(p.selected))
    local ok, m = pcall(p.select, p, 'a') report(m) end)
)LUA"));
    run("content");
    EXPECT_EQ(rows(), (Lines{"[ ]|A", "B"}));
    clickAt(row("B"));
    settle();
    clickBox("A");
    EXPECT_EQ(output(), (Lines{"run b", "B", "toggle true"}));
    run("rows");
    EXPECT_EQ(rows(), Lines{"Z"});
    EXPECT_EQ(output().back(), "nil");
    run("none");
    EXPECT_EQ(output()[output().size() - 2], "nil");
    EXPECT_NE(output().back().find("there is no row with the id \"a\""), std::string::npos);
}

}  // namespace

#endif
