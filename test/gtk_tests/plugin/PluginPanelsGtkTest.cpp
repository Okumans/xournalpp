/*
 * Xournal++
 *
 * xoj.panels: tabs of a plugin in the sidebar
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <chrono>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../gui/SidebarGtkFixture.h"  // for PoisonFreedMemory
#include "control/PageBackgroundChangeController.h"
#include "control/files/DocumentOpener.h"
#include "gui/widgets/ListContents.h"
#include "gui/widgets/RowList.h"
#include "undo/ElementSteps.h"
#include "undo/UndoRedoHandler.h"

#include "PanelDriver.h"
#include "ToastTexts.h"

#ifdef ENABLE_PLUGINS

using xoj::test::runMainLoop;
using xoj::test::waitFor;

namespace {

/// The panel `p`, which reports what it hears, and cmd() for what the test wants to do later
std::string withPanel(const std::string& rest, const std::string& options = "") {
    return R"LUA(
xoj = require('xoj')
function cmd(id, run) return xoj.commands.add{ id = id, label = 'Do ' .. id, icon = 'list-add-symbolic', run = run } end
function try(f, ...)
    local ok, message = pcall(f, ...)
    report(ok and 'ok' or message)
end
p = xoj.panels.add{ id = 'p', label = 'Things', icon = 'view-list-symbolic',
    run = function(row) report('run ' .. row.id) if onRun then onRun(row) end end,
    toggle = function(row, on) report('toggle ' .. row.id .. ' ' .. tostring(on)) if onToggle then onToggle(row, on) end end,
    )LUA" + options +
           "}\n" + rest;
}
const std::string ABC = "p:setRows{ {id = 'a', label = 'A'}, {id = 'b', label = 'B'}, {id = 'c', label = 'C'} }\n";
const std::string MANY = R"LUA(
function many(first, last, step)
    local rows = {}
    for n = first, last, step or 1 do rows[#rows + 1] = { id = n, label = 'Row ' .. n } end
    p:setRows(rows)
end
)LUA";

class PluginPanels: public PanelTest {
protected:
    Lines toasts() const { return xoj::test::toastTexts(window->getToastOverlay()); }
    size_t currentPage() const { return control->getCurrentPageNo(); }
    void addPages(size_t count) {
        for (size_t i = 0; i < count; ++i) {
            control->getPageBackgroundChangeController()->insertNewPage(control->getDocument()->getPageCount(), false);
        }
        settle();
    }
    bool hasTab(const std::string& id) const {
        const auto& tabs = control->getSidebarTabs().getTabs();
        return std::any_of(tabs.begin(), tabs.end(), [&](const auto& tab) { return tab->id == id; });
    }
    void openAnotherDocument() {
        const auto done = std::make_shared<bool>(false);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1,
                                                                             [done](bool) { *done = true; });
        ASSERT_TRUE(waitFor([done] { return *done; }));
        settle();
    }
};

TEST_F(PluginPanels, showsWhatTheRowsSay) {
    startWith(withPanel(R"LUA(
p:setRows{
    { id = 1, label = 'Plain' },
    { id = 2, label = 'All', description = 'More of it', suffix = 12, icon = 'folder-symbolic', checked = true, data = {} },
    { id = 3, label = 'Open', checked = false },
    { id = 4, label = '<b>a</b> & &lt;' },
    { id = 5, label = 'two\nlines\tand a tab' },
    { id = 6, label = 'bad \xff byte' },
    { id = 7, label = '' },
    { id = 8, label = ('ä'):rep(3000) },
    { id = 18 / 2, label = 'a\u{2028}b\u{2029}c\u{85}d' },
}
)LUA"));
    const Lines texts = rows();
    ASSERT_EQ(texts.size(), 9U);
    EXPECT_EQ(texts[0], "Plain");
    EXPECT_EQ(texts[1], "[x]|(icon)|All|More of it|12");
    EXPECT_EQ(texts[2], "[ ]|Open");
    EXPECT_EQ(texts[3], "<b>a</b> & &lt;") << "a text of a script is no markup";
    EXPECT_EQ(texts[4], "two lines and a tab");
    EXPECT_EQ(texts[5], "bad \uFFFD byte");
    EXPECT_EQ(g_utf8_strlen(texts[7].c_str(), -1), 1001);
    EXPECT_EQ(texts[8], "a b c d") << "these begin a new line too";
    EXPECT_FALSE(label("Nothing here"));
}

TEST_F(PluginPanels, theTextOfAnEmptyListIsCleanToo) {
    startWith(withPanel("", "empty = 'bad \\xff\\nbyte' .. ('x'):rep(3000)"));
    GtkWidget* shown = findWidget(GTK_WIDGET(gtkWindow()), [](GtkWidget* w) {
        return GTK_IS_LABEL(w) && gtk_widget_get_mapped(w) && gtk_widget_has_css_class(w, "sidebar-list-empty");
    });
    ASSERT_TRUE(shown);
    const std::string text = gtk_label_get_text(GTK_LABEL(shown));
    EXPECT_EQ(text.rfind("bad \uFFFD bytexx", 0), 0U) << text.substr(0, 30);
    EXPECT_EQ(g_utf8_strlen(text.c_str(), -1), 1001);
}

TEST_F(PluginPanels, anEmptyListSaysSo) {
    startWith(withPanel("cmd('fill', function() p:setRows{ {id = 1, label = 'One'} } end)\n"
                        "cmd('clear', function() p:setRows{} end)",
                        "empty = 'Draw <something>'"));
    EXPECT_TRUE(label("Draw <something>"));
    EXPECT_FALSE(list());
    run("fill");
    EXPECT_EQ(rows(), Lines{"One"});
    EXPECT_FALSE(label("Draw <something>"));
    focus("One");
    run("clear");
    EXPECT_TRUE(label("Draw <something>"));
    EXPECT_EQ(gtk_window_get_focus(gtkWindow()), xournal->getWidget()) << "the keyboard is not lost";
}

TEST_F(PluginPanels, theMouse) {
    startWith(withPanel(ABC));
    click("B");
    EXPECT_EQ(output(), Lines{"run b"});
    EXPECT_EQ(marked(), "B");
    // The second click of a double click
    clickAt(row("B"));
    clickAt(row("B"), 2);
    settle();
    EXPECT_EQ(output(), (Lines{"run b", "run b"}));
}

TEST_F(PluginPanels, theButtonGoesUpSomewhereElse) {
    startWith(withPanel(ABC));
    GtkEventController* click = controller(GTK_TYPE_GESTURE_CLICK);
    const auto at = [&](const char* text) {
        const graphene_rect_t b = xoj::sidebar_test::boundsIn(row(text), list());
        return std::pair<double, double>(b.origin.x + b.size.width / 2, b.origin.y + b.size.height / 2);
    };
    const auto a = at("A");
    const auto c = at("C");
    g_signal_emit_by_name(click, "pressed", 1, a.first, a.second);
    g_signal_emit_by_name(click, "released", 1, c.first, c.second);
    settle();
    EXPECT_EQ(output(), Lines{});
}

TEST_F(PluginPanels, theKeyboard) {
    startWith(withPanel("p:setRows{ {id = 'a', label = 'A'}, {id = 'b', label = 'B', checked = false} }"));
    focus("A");
    EXPECT_TRUE(key(GDK_KEY_Return));
    EXPECT_TRUE(key(GDK_KEY_space)) << "a row without a box: as Enter";
    EXPECT_EQ(output(), (Lines{"run a", "run a"}));
    focus("B");
    EXPECT_TRUE(key(GDK_KEY_space));
    EXPECT_TRUE(key(GDK_KEY_KP_Enter));
    EXPECT_EQ(output(), (Lines{"run a", "run a", "toggle b true", "run b"}));
    EXPECT_FALSE(key(GDK_KEY_Return, GDK_CONTROL_MASK)) << "this is for others";
    EXPECT_FALSE(key(GDK_KEY_Down)) << "GTK knows better";
    EXPECT_TRUE(key(GDK_KEY_Escape));
    EXPECT_EQ(gtk_window_get_focus(gtkWindow()), xournal->getWidget());
}

/// The buttons are not behind all rows
TEST_F(PluginPanels, tabLeavesTheList) {
    // A box can take the keyboard for itself
    startWith(withPanel(ABC + "cmd('boxes', function() p:setRows{ {id = 'a', label = 'A', checked = true} } end)",
                        "buttons = { cmd('x', function() end) }"));
    const auto tab = [&](GtkDirectionType direction) {
        g_signal_emit_by_name(gtkWindow(), "move-focus", direction);
        settle();
    };
    for (const char* text: {"A", "[x]|A"}) {
        focus(text);
        tab(GTK_DIR_TAB_FORWARD);
        EXPECT_EQ(gtk_window_get_focus(gtkWindow()), button("Do x")) << text;
        tab(GTK_DIR_TAB_BACKWARD);
        EXPECT_EQ(withKeyboard(), text);
        run("boxes");
    }
}

TEST_F(PluginPanels, theCommandOpensItForTheKeyboard) {
    startWith(withPanel(ABC, "accelerator = '<Control><Alt>F9'"));
    control->getSidebar()->selectTab(xoj::sidebar::PAGES_TAB);
    control->setShowSidebar(false);
    runMainLoop();
    EXPECT_FALSE(list());
    EXPECT_EQ(control->getCommands().find("panel:calltest.p")->spec.label, "Show Things");
    ASSERT_EQ(actionsFor("<Control><Alt>F9").size(), 1U);
    ASSERT_TRUE(control->getCommands().run("panel:calltest.p"));
    runMainLoop(400);
    ASSERT_TRUE(list());
    EXPECT_EQ(withKeyboard(), "A");
}

TEST_F(PluginPanels, theCommandPaletteOpensItForTheKeyboard) {
    startWith(withPanel(ABC));
    control->getSidebar()->selectTab(xoj::sidebar::PAGES_TAB);
    control->setShowSidebar(false);
    gtk_widget_grab_focus(control->getWindow()->getXournal()->getWidget());
    runMainLoop();
    runFromPalette("Show Things");
    ASSERT_TRUE(list());
    EXPECT_EQ(withKeyboard(), "A");
}

/// A panel with blocks is like one with a list: each way to show it by a command takes the keyboard into it
TEST_F(PluginPanels, aCommandMovesTheKeyboardIntoAPanelWithBlocks) {
    startWith(R"LUA(
local xoj = require('xoj')
p = xoj.panels.add{ id = 'p', label = 'Things', icon = 'view-list-symbolic' }
p:setContent{ { kind = 'label', text = 'A' }, { kind = 'button', id = 'b', label = 'Press', run = function() end } }
)LUA");
    const auto pressHasKeyboard = [this]() {
        GtkWidget* focus = gtk_window_get_focus(gtkWindow());
        return focus && GTK_IS_BUTTON(focus) && label("Press") && gtk_widget_is_ancestor(label("Press"), focus);
    };
    // Another tab in a hidden sidebar, another tab in a shown one, and the panel itself on screen already
    struct Before {
        const char* name;
        bool sidebarOut;
        bool onScreen;
    };
    for (const Before& before: {Before{"hidden", false, false}, Before{"another tab", true, false},
                                Before{"on screen", true, true}}) {
        const auto leaveIt = [&]() {
            if (!before.onScreen) {
                control->getSidebar()->selectTab(xoj::sidebar::PAGES_TAB);
            }
            control->setShowSidebar(before.sidebarOut);
            gtk_widget_grab_focus(control->getWindow()->getXournal()->getWidget());
            runMainLoop(400);
        };
        leaveIt();
        runFromPalette("Show Things");
        EXPECT_TRUE(pressHasKeyboard()) << "palette, " << before.name;

        leaveIt();
        ASSERT_TRUE(control->getCommands().run("panel:calltest.p"));
        runMainLoop(400);
        EXPECT_TRUE(pressHasKeyboard()) << "the command, " << before.name;
    }
}

/// GTK asks a text first, which must not say that the keyboard is there now
TEST_F(PluginPanels, theKeyboardMovesPastTheTextOfAPanelWithBlocks) {
    startWith(R"LUA(
local xoj = require('xoj')
p = xoj.panels.add{ id = 'p', label = 'Things', icon = 'view-list-symbolic' }
p:setContent{ { kind = 'label', text = 'A' }, { kind = 'button', id = 'b', label = 'Press', run = function() end } }
)LUA");
    GtkWidget* view = label("A");
    ASSERT_TRUE(view);
    while (view && !GTK_IS_SCROLLED_WINDOW(view)) {
        view = gtk_widget_get_parent(view);
    }
    ASSERT_TRUE(view);
    ASSERT_TRUE(gtk_widget_child_focus(view, GTK_DIR_TAB_FORWARD));
    GtkWidget* focus = gtk_window_get_focus(gtkWindow());
    ASSERT_TRUE(focus);
    EXPECT_TRUE(GTK_IS_BUTTON(focus)) << G_OBJECT_TYPE_NAME(focus);
}

/// panel:show() in a command of the plugin is such a command too. A panel which is there already takes nothing
TEST_F(PluginPanels, showingItFromTheScriptMovesTheKeyboardOnlyIfItWasNotThere) {
    startWith(withPanel(ABC + "cmd('show', function() p:show() end)"));
    control->getSidebar()->selectTab(xoj::sidebar::PAGES_TAB);
    control->setShowSidebar(false);
    GtkWidget* page = control->getWindow()->getXournal()->getWidget();
    gtk_widget_grab_focus(page);
    runMainLoop();
    run("show");
    runMainLoop(400);
    ASSERT_TRUE(list());
    EXPECT_EQ(withKeyboard(), "A");

    gtk_widget_grab_focus(page);
    run("show");
    runMainLoop(400);
    EXPECT_EQ(gtk_window_get_focus(gtkWindow()), page);
}

TEST_F(PluginPanels, theBoxShowsWhatTheRowSays) {
    startWith(withPanel(R"LUA(
local done = false
function show() p:setRows{ {id = 'a', label = 'A', checked = done} } end
cmd('accept', function() onToggle = function(row, on) done = on show() end end)
show()
)LUA"));
    clickBox("A");
    EXPECT_EQ(rows(), Lines{"[ ]|A"}) << "the script did nothing";
    run("accept");
    clickBox("A");
    EXPECT_EQ(rows(), Lines{"[x]|A"});
    clickBox("A");
    EXPECT_EQ(rows(), Lines{"[ ]|A"});
    EXPECT_EQ(output(), (Lines{"toggle a true", "toggle a true", "toggle a false"}));
    // A click on the box does not go to the row
    clickAt(box("A"));
    settle();
    EXPECT_EQ(output().size(), 3U);
}

TEST_F(PluginPanels, runGetsTheTableOfTheScript) {
    startWith(withPanel(R"LUA(
local mine = { id = 'a', label = 'A', data = { 5 } }
p:setRows{ mine }
onRun = function(row) report(row == mine and row.data[1]) report(p.selected == mine) end
cmd('selected', function() report(p.selected and p.selected.id) end)
cmd('select', function() p:select('a') end)
cmd('none', function() p:select(nil) end)
cmd('again', function() p:select(nil) p:select(mine) p:select(p.selected) report(p.selected == mine) end)
cmd('wrong', function()
    for _, id in ipairs{ 'z', {}, { id = {} }, { id = 'z' }, { id = '' }, 1.5, true } do try(p.select, p, id) end
end)
)LUA"));
    run("selected");
    click("A");
    run("none");
    EXPECT_EQ(marked(), "");
    run("selected");
    run("select");
    run("selected");
    EXPECT_EQ(output(), (Lines{"nil", "run a", "5", "true", "nil", "a"})) << "select() calls nothing";
    EXPECT_EQ(marked(), "A");
    run("again");
    EXPECT_EQ(marked(), "A");
    run("wrong");
    const Lines lines = output();
    ASSERT_EQ(lines.size(), 14U);
    EXPECT_EQ(lines[6], "true") << "a row is as good as its id";
    for (const size_t i: {7, 10}) {
        EXPECT_NE(lines[i].find("there is no row with the id \"z\""), std::string::npos) << lines[i];
    }
    for (const size_t i: {8, 9, 11, 12, 13}) {
        EXPECT_NE(lines[i].find("needs the id of a row, a row, or nil"), std::string::npos) << lines[i];
    }
}

TEST_F(PluginPanels, whatIsWrongIsSaid) {
    startWith(withPanel(ABC + R"LUA(
local function rows(...) try(p.setRows, p, { ... }) end
cmd('go', function()
    rows(5)
    rows{ label = 'x' }
    rows{ id = '', label = 'x' }
    rows{ id = 1.5, label = 'x' }
    rows{ id = 1, label = 'x', 5 }
    rows{ id = 1, label = 'x', [true] = 5 }
    rows({ id = 1, label = 'x' }, { id = 2 })
    rows{ id = 17, lable = 'x' }
    rows{ id = 1, label = {} }
    rows{ id = 1, label = 'x', checked = 1 }
    rows{ id = 1, label = 'x', target = 5 }
    rows{ id = 1, label = 'x', icon = '../../secret.png' }
    rows{ id = 1, label = 'x', icon = '/etc/icon' }
    rows({ id = 17, label = 'x' }, { id = '17', label = 'y' })
    try(p.setRows, p, { a = 1 })
    try(p.setRows, p, 5)
    try(p.setRows, {})
    try(p.setRows, xoj)
end)
)LUA"));
    run("go");
    const Lines lines = output();
    const Lines expected{"row 1 is not a table",
                         "row 1: needs an \"id\"",
                         "row 1: needs an \"id\"",
                         "row 1: \"id\" must be a text or a whole number",
                         "row 1 (1): has a value without a name",
                         "row 1 (1): has a value without a name",
                         "row 2 (2): needs a \"label\"",
                         "row 1 (17): unknown field \"lable\"",
                         "row 1 (1): \"label\" must be a text",
                         "\"checked\" must be true or false",
                         "\"target\" must be a page, a layer or an element",
                         "there is no image \"../../secret.png\" in the folder of the plugin",
                         "\"icon\" is the name of an icon",
                         "row 2 (17): this id is there twice",
                         "must be a list of tables",
                         "must be a list of tables",
                         "call its functions with a colon",
                         "call its functions with a colon"};
    ASSERT_EQ(lines.size(), expected.size());
    for (size_t i = 0; i < lines.size(); ++i) {
        EXPECT_NE(lines[i].find(expected[i]), std::string::npos) << lines[i];
    }
    EXPECT_EQ(rows(), (Lines{"A", "B", "C"})) << "nothing of a wrong list is shown";
}

TEST_F(PluginPanels, whatIsWrongWithAPanelIsSaid) {
    startWith(withPanel(R"LUA(
local plain = xoj.commands.add{ id = 'plain', label = 'x', run = function() end }
local good = cmd('good', function() end)
local function add(more)
    local o = { id = 'q', label = 'Q', icon = 'folder-symbolic' }
    for k, v in pairs(more) do if v == 'nil' then o[k] = nil else o[k] = v end end
    try(xoj.panels.add, o)
end
add{ label = 'nil' }
add{ icon = 'nil' }
add{ id = 'a b' }
add{ id = 'p' }
add{ run = 5 }
add{ rows = {} }
add{ buttons = { 5 } }
add{ buttons = { plain } }
add{ buttons = { good, good } }
add{ buttons = {} }
add{ buttons = { { id = 'other.command' } } }
add{ icon = 'missing.svg' }
for _, id in ipairs{ '1', '2', '3', '4' } do add{ id = id } end
try(xoj.document.edit, 'x', function() add{ id = 'e' } end)
try(function() p:show() end)
)LUA"));
    const Lines lines = output();
    const Lines expected{"label",
                         "icon",
                         "id",
                         "there is a panel with this id already",
                         "\"run\" must be a function",
                         "rows",
                         "button 1 is not a command of this plugin",
                         "(\"calltest.plain\") needs an \"icon\"",
                         "is there twice",
                         "1 to 4 commands",
                         "is not a command of this plugin",
                         "there is no image \"missing.svg\"",
                         "ok",
                         "ok",
                         "ok",
                         "at most 4 panels"};
    ASSERT_GE(lines.size(), expected.size() + 2);
    for (size_t i = 0; i < expected.size(); ++i) {
        EXPECT_NE(lines[i].find(expected[i]), std::string::npos) << i << ": " << lines[i];
    }
    EXPECT_NE(lines[expected.size()], "ok") << "not inside of an edit";
    EXPECT_NE(lines.back().find("after an action of the user only"), std::string::npos) << lines.back();
}

// Targets

TEST_F(PluginPanels, aClickGoesToTheTarget) {
    startWith(withPanel(R"LUA(
cmd('show', function()
    local page = xoj.document.page(3)
    local e
    xoj.document.edit('Add', function()
        e = page:layer(1):insert{ kind = 'text', text = 'Far', x = 50, y = 700 }
    end)
    p:setRows{ { id = 'page', label = 'Page', target = page }, { id = 'layer', label = 'Layer', target = page:layer(1) },
               { id = 'e', label = 'Element', target = e }, { id = 'none', label = 'None' } }
end)
cmd('remove', function() xoj.document.edit('Remove', function() p.selected.target:remove() end) end)
)LUA"));
    addPages(3);
    run("show");
    ASSERT_EQ(rows().size(), 4U);
    const auto from = [&](const char* text) {
        control->getScrollHandler()->jumpToPage(0);
        runMainLoop();
        EXPECT_EQ(currentPage(), 0U);
        click(text);
        runMainLoop();
        return currentPage() + 1;
    };
    EXPECT_EQ(from("Page"), 3U);
    EXPECT_EQ(from("Layer"), 3U);
    EXPECT_EQ(from("Element"), 3U);
    EXPECT_EQ(from("None"), 1U);
    EXPECT_EQ(output(), (Lines{"run page", "run layer", "run e", "run none"}));

    // It goes, and comes back
    click("Element");
    const size_t steps = output().size();
    undo();
    EXPECT_EQ(from("Element"), 1U);
    EXPECT_EQ(output().size(), steps) << "run is not called for what is gone";
    EXPECT_EQ(toasts().back(), "This is not in the document any more");
    control->getUndoRedoHandler()->redo();
    settle();
    EXPECT_EQ(from("Element"), 3U);
    EXPECT_EQ(output().size(), steps + 1);

    openAnotherDocument();
    for (const char* text: {"Page", "Layer", "Element"}) {
        click(text);
    }
    EXPECT_EQ(output().size(), steps + 1) << "nor after another document was opened";
}

// What `run` and `toggle` may do

TEST_F(PluginPanels, runMayTakeThePanelAway) {
    const xoj::sidebar_test::PoisonFreedMemory poison;
    for (const std::string how: {"click", "key", "box"}) {
        SCOPED_TRACE(how);
        const std::string script =
                withPanel("p:setRows{ {id = 'a', label = 'A', checked = true} }\n"
                          "onRun = function(row) p:remove() report(row.label) try(p.setRows, p, {}) p:remove() "
                          "end\nonToggle = onRun");
        startWith(script);
        if (how == "click") {
            click("A");
        } else if (how == "key") {
            focus("A");
            controller(GTK_TYPE_EVENT_CONTROLLER_KEY);
            key(GDK_KEY_Return);
        } else {
            clickBox("A");
        }
        runMainLoop();
        EXPECT_FALSE(hasTab("calltest.p"));
        EXPECT_FALSE(control->getCommands().find("panel:calltest.p"));
        const Lines lines = output();
        ASSERT_EQ(lines.size(), 3U);
        EXPECT_EQ(lines[1], "A") << "the row is still that of the script";
        EXPECT_NE(lines[2].find("was removed"), std::string::npos);
        TearDown();
        result.clear();
        files.clear();
    }
}

TEST_F(PluginPanels, runMayMakeThePanelAnew) {
    const xoj::sidebar_test::PoisonFreedMemory poison;
    startWith(withPanel(ABC + R"LUA(
onRun = function()
    p:remove()
    p = xoj.panels.add{ id = 'p', label = 'New things', icon = 'folder-symbolic' }
    p:setRows{ {id = 'a', label = 'New A'} }
end)LUA"));
    click("A");
    runMainLoop();
    EXPECT_TRUE(hasTab("calltest.p"));
    openPanel();
    EXPECT_EQ(rows(), Lines{"New A"});
}

TEST_F(PluginPanels, runMayOpenADocument) {
    const xoj::sidebar_test::PoisonFreedMemory poison;
    // The document of the window, once more
    const std::string pdf =
            (fs::path(g_get_tmp_dir()) / ("xoj-tool-char-" + std::to_string(getpid()) + ".pdf")).string();
    startWith(withPanel(ABC + "onRun = function() app.openFile('" + pdf +
                        "', 1, true) end\n"
                        "xoj.events.on('documentReplaced', function() report('replaced') "
                        "p:setRows{ {id = 'n', label = 'New'} } end)"),
              "");
    const size_t before = output().size();
    ASSERT_EQ(rows(), Lines{"New"});
    click("New");
    EXPECT_TRUE(waitFor([&] { return output().size() == before + 2; }));
    runMainLoop();
    EXPECT_EQ(rows(), Lines{"New"}) << "the panel stays open";
}

TEST_F(PluginPanels, runMaySetRows) {
    startWith(withPanel(ABC +
                        "onRun = function(row) for i = 1, 5 do p:setRows{ {id = i, label = 'R' .. i}, row } end end"));
    click("B");
    EXPECT_EQ(rows(), (Lines{"R5", "B"}));
    EXPECT_EQ(marked(), "B");
}

TEST_F(PluginPanels, runMayAddMorePanels) {
    startWith(withPanel(ABC +
                        "onRun = function() for i = 1, 3 do xoj.panels.add{ id = 'q' .. i, label = 'Q' .. i, icon = "
                        "'folder-symbolic' }:show() end end"));
    click("A");
    runMainLoop();
    GtkWidget* tab = button("Q3");
    ASSERT_TRUE(tab || button("Q1"));
    EXPECT_TRUE(label("Nothing here")) << "the last one is open, and has no rows";
}

TEST_F(PluginPanels, runIsAnActionOfTheUser) {
    startWith(withPanel(ABC + R"LUA(
onRun = function(row)
    try(xoj.document.edit, 'Insert', function()
        xoj.document.page(1):layer(1):insert{ kind = 'text', text = row.label, x = 5, y = 5 }
    end)
end)LUA"));
    const size_t before = elementCount();
    click("A");
    EXPECT_EQ(output(), (Lines{"run a", "ok"}));
    EXPECT_EQ(elementCount(), before + 1);
    undo();
    EXPECT_EQ(elementCount(), before) << "one step";
    control->block("Working");
    click("A");
    EXPECT_EQ(output().size(), 2U) << "not while the program is busy";
    control->unblock("Working");
}

TEST_F(PluginPanels, itsFunctionsMayDoWhatThePluginMay) {
    addPlugin("calltest", R"LUA(
local xoj = require('xoj')
local p = xoj.panels.add{ id = 'p', label = 'P', icon = 'folder-symbolic', run = function()
    local ok = pcall(function() return assert(io.open('/etc/hostname')) end)
    local program = pcall(function() xoj.process.run{ argv = { 'true' } } end)
    xoj.toast(tostring(ok) .. ' ' .. tostring(program))
end }
p:setRows{ { id = 1, label = 'A' } }
)LUA",
              "api=2\npermissions=\n");
    startWindow();
    openPanel();
    click("A");
    ASSERT_FALSE(toasts().empty());
    EXPECT_EQ(toasts().back(), "false false");
}

TEST_F(PluginPanels, anErrorInRunIsReportedAndThePanelStays) {
    startWith(withPanel(ABC + "onRun = function() error('broken') end"));
    click("A");
    EXPECT_EQ(messageDialogs().size(), 1U);
    destroyMessageDialogs();
    EXPECT_EQ(rows(), (Lines{"A", "B", "C"}));
}

// The plugin goes

TEST_F(PluginPanels, thePluginGoesWhileItsPanelIsOpen) {
    const xoj::sidebar_test::PoisonFreedMemory poison;
    startWith(withPanel(ABC + "p:select('b')", "buttons = { cmd('x', function() end) }"));
    for (int i = 0; i < 3; ++i) {
        focus("A");
        plugins().setOn("calltest", false);
        settle();
        EXPECT_FALSE(hasTab("calltest.p"));
        EXPECT_FALSE(list());
        plugins().setOn("calltest", true);
        settle();
        openPanel();
        EXPECT_EQ(rows(), (Lines{"A", "B", "C"}));
        EXPECT_EQ(marked(), "B");
        plugins().reload("calltest");
        settle();
        openPanel();
        EXPECT_EQ(rows(), (Lines{"A", "B", "C"}));
    }
}

/// The click is noted, but the plugin goes before it is run
TEST_F(PluginPanels, thePluginGoesRightAfterAClick) {
    const xoj::sidebar_test::PoisonFreedMemory poison;
    startWith(withPanel("p:setRows{ {id = 'a', label = 'A', checked = false} }"));
    clickAt(row("A"));
    gtk_widget_activate(box("A"));
    plugins().setOn("calltest", false);
    settle();
    EXPECT_EQ(output(), Lines{});
}

TEST_F(PluginPanels, thePluginIsUnloadedByItsOwnRow) {
    const xoj::sidebar_test::PoisonFreedMemory poison;
    startWith(withPanel(ABC));
    // As the plugin manager would, while the function runs: the unloading waits for its end
    for (const bool reload: {true, false}) {
        openPanel();
        const auto listening = control->getCommands().find("panel:calltest.p");
        ASSERT_TRUE(listening);
        g_idle_add_full(
                G_PRIORITY_HIGH,
                +[](gpointer d) -> gboolean {
                    static_cast<PluginController*>(d)->reload("calltest");
                    return G_SOURCE_REMOVE;
                },
                &plugins(), nullptr);
        clickAt(row("A"));
        if (!reload) {
            plugins().setOn("calltest", false);
        }
        settle();
        EXPECT_EQ(hasTab("calltest.p"), reload);
    }
}

TEST_F(PluginPanels, aPluginWhichFailsToLoadLeavesNoPanel) {
    addPlugin("calltest", withPanel(ABC + "error('no')"), "api=2\npermissions=files\n");
    startWindow();
    EXPECT_FALSE(hasTab("calltest.p"));
    EXPECT_FALSE(control->getCommands().find("panel:calltest.p"));
}

// Buttons

TEST_F(PluginPanels, theButtonsAreCommands) {
    const xoj::sidebar_test::PoisonFreedMemory poison;
    startWith(withPanel(ABC + "cmd('gone', function() one:remove() end)",
                        "buttons = { (function() one = cmd('one', function() report('one') end) return one end)(), "
                        "cmd('two', function() report('two') end) }"));
    ASSERT_TRUE(button("Do one"));
    clickButton("Do two");
    EXPECT_EQ(output(), Lines{"two"});
    run("gone");
    EXPECT_FALSE(button("Do one"));
    EXPECT_TRUE(button("Do two"));
}

// Many rows, and often

TEST_F(PluginPanels, tenThousandRows) {
    startWith(withPanel(MANY + "cmd('go', function() many(1, 10000) end) cmd('more', function() many(1, 12000) end)\n"
                               "cmd('odd', function() many(1, 20000, 2) end)"));
    const auto timed = [&](const char* name) {
        const auto start = std::chrono::steady_clock::now();
        EXPECT_TRUE(control->getCommands().run(std::string("calltest.") + name));
        pump();
        const auto took =
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
        std::cout << "[ TIME     ] " << name << ": " << took.count() << " ms\n";
        return took.count();
    };
    EXPECT_LT(timed("go"), 1500);
    EXPECT_EQ(rowCount(), 10000U);
    EXPECT_LT(rowWidgets().size(), 300U);
    EXPECT_LT(timed("go"), 1500);
    EXPECT_LT(timed("odd"), 1500);
    EXPECT_EQ(rowCount(), 10000U);
    EXPECT_FALSE(label("2000 more are not shown"));
    timed("more");
    EXPECT_EQ(rowCount(), 10000U);
    EXPECT_TRUE(label("2000 more are not shown"));
}

TEST_F(PluginPanels, thePlaceTheMarkAndTheKeyboardStay) {
    startWith(withPanel(MANY + R"LUA(
cmd('go', function() many(1, 500) end)
cmd('mark', function() p:select(250) end)
cmd('before', function() many(-20, 500) end)
cmd('without', function() many(1, 249) end)
)LUA"));
    run("go");
    run("mark");
    runMainLoop();
    ASSERT_TRUE(row("Row 250")) << "it was brought into sight";
    EXPECT_EQ(marked(), "Row 250");
    focus("Row 250");
    const float y = yOf("Row 250");
    for (int i = 0; i < 3; ++i) {
        run("before");
        EXPECT_NEAR(yOf("Row 250"), y, 1);
        EXPECT_EQ(marked(), "Row 250");
        EXPECT_EQ(withKeyboard(), "Row 250");
        run("go");
        EXPECT_NEAR(yOf("Row 250"), y, 1);
        EXPECT_EQ(withKeyboard(), "Row 250");
    }
    run("without");
    EXPECT_EQ(marked(), "");
    EXPECT_EQ(withKeyboard(), "Row 249") << "the nearest one";
}

/// The widgets of the rows are used again for others
TEST_F(PluginPanels, aRowOutOfSightChangesNoOther) {
    startWith(withPanel(MANY + R"LUA(
cmd('go', function() many(1, 500) end)
cmd('first', function()
    local rows = {}
    for n = 1, 500 do rows[n] = { id = n, label = (n <= 60 and 'Other ' or 'Row ') .. n } end
    p:setRows(rows)
end)
)LUA"));
    run("go");
    gtk_adjustment_set_value(gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(list())), 10000);
    settle();
    run("first");
    ASSERT_FALSE(rows().empty());
    for (const std::string& text: rows()) {
        EXPECT_EQ(text.rfind("Row ", 0), 0U) << text;
    }
}

/// More changes than are made one by one. The row with the keyboard is out of sight, if there is one
TEST_F(PluginPanels, whatIsSeenStaysWithoutTheKeyboard) {
    startWith(withPanel(MANY + R"LUA(
cmd('go', function() many(1, 2000) end)
cmd('back', function() many(2000, 1, -1) end)
)LUA"));
    const auto first = [&] {
        for (GtkWidget* w: rowWidgets()) {
            if (yOf(textOf(w)) >= 0) {
                return textOf(w);
            }
        }
        return std::string();
    };
    for (const bool withFocus: {false, true}) {
        run("go");
        if (withFocus) {
            gtk_adjustment_set_value(gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(list())), 0);
            settle();
            focus("Row 3");
        }
        gtk_adjustment_set_value(gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(list())), 30000);
        settle();
        const std::string seen = first();
        const float y = yOf(seen);
        ASSERT_NE(seen, "Row 3");
        run("back");
        ASSERT_TRUE(row(seen)) << seen << " is out of sight, now there is " << first();
        EXPECT_NEAR(yOf(seen), y, gtk_widget_get_height(row(seen))) << withFocus;
        EXPECT_EQ(withKeyboard() != "", withFocus) << "the keyboard is still in the list";
    }
}

/// The rows are made again for each change of the document, which is not a change of the document
TEST_F(PluginPanels, theRowsOfEachChange) {
    startWith(withPanel(R"LUA(
local times = 0
xoj.events.on('pagesEdited', function()
    times = times + 1
    local rows = {}
    for n = 1, 200 do rows[n] = { id = n, label = 'Row ' .. n, suffix = times } end
    p:setRows(rows)
end)
cmd('times', function() report(times) times = 0 end)
)LUA"));
    run("times");  // Those of the start
    const Lines atStart = output();
    for (int i = 0; i < 20; ++i) {
        auto stroke = std::make_unique<Stroke>();
        stroke->addPoint(Point(100, 100));
        stroke->addPoint(Point(200, 100));
        xoj::undo::insertAsStep(*control->getDocument(), *control->getUndoRedoHandler(), page,
                                *page->getSelectedLayer(), std::move(stroke));
        pump();
        if (i == 5) {
            focus("Row 5");
        }
    }
    settle();
    EXPECT_EQ(withKeyboard(), "Row 5|20");
    runMainLoop(300);
    run("times");
    EXPECT_EQ(output(), (Lines{atStart.at(0), "20"})) << "and it ends";
}

/// The rows of a panel which is not on screen cost nothing but their memory
TEST_F(PluginPanels, aHiddenPanelIsUpToDateWhenItIsOpened) {
    startWith(withPanel(MANY + "many(1, 3) cmd('go', function() many(1, 5) p:select(4) end)"));
    control->getSidebar()->selectTab(xoj::sidebar::PAGES_TAB);
    runMainLoop();
    run("go");
    openPanel();
    EXPECT_EQ(rows(), (Lines{"Row 1", "Row 2", "Row 3", "Row 4", "Row 5"}));
    EXPECT_EQ(marked(), "Row 4");
}

// A waiting script and the time

TEST_F(PluginPanels, aScriptWhichTakesTooLongIsStopped) {
    startWith(withPanel(MANY + R"LUA(
xoj.events.on('selectionChanged', function() end)
xoj.events.on('pagesEdited', function() report('start') while true do many(1, 100) end end)
)LUA"));
    addStroke(100);
    const auto start = std::chrono::steady_clock::now();
    runMainLoop(100);
    waitFor([this] { return !messageDialogs().empty(); }, 5);
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(4));
    EXPECT_EQ(rowCount(), 100U) << "the rows of the last call which ended";
    destroyMessageDialogs();
}

/// As in LuaToolOptions.aClickWhileTheScriptWaits
TEST_F(PluginPanels, aClickWhileTheScriptWaits) {
    const xoj::sidebar_test::PoisonFreedMemory poison;
    startWith(withPanel(std::string("p:setRows{ {id = 'a', label = 'A', checked = false} }\n") + R"LUA(
cmd('wait', function()
    app.changeActionState('grid-snapping', not app.getActionState('grid-snapping'))
    report('goes on')
    try(p.setRows, p, {})
end)
onRun = function() local start = os.clock() while os.clock() - start < 0.1 do end end
onToggle = function() p:remove() end
)LUA"));
    std::function<void()> user = [&]() {
        clickAt(row("A"));
        settle();
        gtk_widget_activate(box("A"));
        settle();
        plugins().setOn("calltest", false);
        settle();
    };
    auto action = control->getActionDatabase()->getAction(Action::GRID_SNAPPING);
    const gulong handler = g_signal_connect(
            action.get(), "notify::state",
            G_CALLBACK(+[](GObject*, GParamSpec*, gpointer fn) { (*static_cast<std::function<void()>*>(fn))(); }),
            &user);
    EXPECT_TRUE(control->getCommands().run("calltest.wait"));
    g_signal_handler_disconnect(action.get(), handler);
    settle();
    const Lines lines = output();
    ASSERT_EQ(lines.size(), 4U);
    EXPECT_EQ(lines[0], "run a");
    EXPECT_EQ(lines[1], "toggle a true");
    EXPECT_EQ(lines[2], "goes on") << "with the time it had";
    EXPECT_NE(lines[3].find("was removed"), std::string::npos) << lines[3];
    EXPECT_FALSE(hasTab("calltest.p"));
}

/// A click has a time of its own: it takes nothing from the script which waits
TEST_F(PluginPanels, aLongClickWhileTheScriptWaits) {
    startWith(withPanel(ABC + R"LUA(
local function spin(seconds) local start = os.clock() while os.clock() - start < seconds do end end
cmd('wait', function()
    app.changeActionState('grid-snapping', not app.getActionState('grid-snapping'))
    spin(0.3)
    report('goes on')
end)
onRun = function() spin(0.6) report('clicked') end
)LUA"),
              "timeLimit=0.8\n");
    std::function<void()> user = [&]() { click("A"); };
    auto action = control->getActionDatabase()->getAction(Action::GRID_SNAPPING);
    const gulong handler = g_signal_connect(
            action.get(), "notify::state",
            G_CALLBACK(+[](GObject*, GParamSpec*, gpointer fn) { (*static_cast<std::function<void()>*>(fn))(); }),
            &user);
    control->getCommands().run("calltest.wait");
    g_signal_handler_disconnect(action.get(), handler);
    settle();
    EXPECT_EQ(output(), (Lines{"run a", "clicked", "goes on"}));
}

#ifndef NDEBUG
/// The first one would hear of nothing any more
TEST_F(PluginPanels, thereIsOneListForTheRows) {
    adw_init();
    const auto contents = std::make_shared<xoj::gui::ListContents>();
    const xoj::gui::RowList first(contents, {});
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";
    EXPECT_DEATH(xoj::gui::RowList(contents, {}), "changed");
}
#endif

// The screen reader

TEST_F(PluginPanels, namesForTheScreenReader) {
    startWith(withPanel("p:setRows{ {id = 'a', label = 'A', description = 'More', suffix = 3, checked = true} }",
                        "buttons = { cmd('x', function() end) }"));
    GtkWidget* line = row("A");
    ASSERT_TRUE(line);
    EXPECT_STREQ(gtk_test_accessible_check_property(GTK_ACCESSIBLE(line), GTK_ACCESSIBLE_PROPERTY_LABEL, "A"), nullptr);
    EXPECT_STREQ(gtk_test_accessible_check_property(GTK_ACCESSIBLE(line), GTK_ACCESSIBLE_PROPERTY_DESCRIPTION,
                                                    "Checked, More, 3"),
                 nullptr);
    EXPECT_STREQ(gtk_test_accessible_check_property(GTK_ACCESSIBLE(list()), GTK_ACCESSIBLE_PROPERTY_LABEL, "Things"),
                 nullptr);
    EXPECT_FALSE(gtk_widget_get_focusable(box("A"))) << "one stop for each row";
}

}  // namespace

#endif
