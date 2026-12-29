/*
 * Xournal++
 *
 * The commands of plugins in the context menus of the sidebar, also while such a menu is open, and the pages on which
 * they work
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../plugin/LuaApiFixture.h"
#include "control/commands/CommandRegistry.h"
#include "gui/menus/ContextMenuSection.h"

#include "SidebarGtkFixture.h"
#include "SidebarMenus.h"

using namespace xoj::sidebar_test;
using Lines = std::vector<std::string>;

namespace {

constexpr size_t LAYERSTACK_TAB = 3;

class ContextMenuSectionGtkTest: public SidebarGtkFixture {
protected:
    void SetUp() override {
        SidebarGtkFixture::SetUp();
        if (!IsSkipped()) {
            makePages(4);
        }
    }
    void TearDown() override {
        registrations.clear();
        SidebarGtkFixture::TearDown();
    }

    CommandRegistry& commands() const { return control->getCommands(); }
    GtkWidget* area(const char* cssClass) const { return shownArea(GTK_WIDGET(control->getGtkWindow()), cssClass); }
    GtkWidget* pageMenu() const { return contextMenuOf(area("pages-sidebar")); }

    void add(const std::string& id, const std::string& group = "One", std::optional<bool> checked = {},
             const std::vector<CommandMenu>& menus = {CommandMenu::PAGES}) {
        CommandSpec spec;
        spec.id = id;
        spec.label = id;
        spec.group = {"/plugins/" + group, group};
        spec.checked = checked;
        spec.run = [this, id] { ran.push_back(id); };
        for (const CommandMenu menu: menus) {
            spec.contextMenus.add(menu);
        }
        registrations.push_back(commands().add(std::move(spec)));
        ASSERT_TRUE(registrations.back());
    }

    /// The part of the menu which plugins added
    static Lines added(GtkWidget* popover) {
        Lines lines = describe(popover);
        const Lines builtIn{"Insert ", "Duplicate", "Resize", "  Ro",   "  Re",  "Rotate", "Move ",  "Merge",
                            "Export ", "Print ",    "New ",   "Rename", "Show ", "Hide ",  "Delete", "--"};
        std::erase_if(lines, [&](const std::string& line) {
            return std::any_of(builtIn.begin(), builtIn.end(),
                               [&](const std::string& start) { return line.rfind(start, 0) == 0; });
        });
        return lines;
    }

    /// The entry which is on screen now in the open menu. nullptr if there is none
    static GtkWidget* entry(GtkWidget* popover, const std::string& label) {
        return findWidget(popover, [&](GtkWidget* w) {
            return g_strcmp0(G_OBJECT_TYPE_NAME(w), "GtkModelButton") == 0 && gtk_widget_get_mapped(w) &&
                   gtk_widget_get_child_visible(w) && findWidget(w, [&](GtkWidget* c) {
                       return GTK_IS_LABEL(c) && label == gtk_label_get_text(GTK_LABEL(c));
                   });
        });
    }
    static void choose(GtkWidget* popover, const std::string& label) {
        GtkWidget* button = entry(popover, label);
        ASSERT_NE(button, nullptr) << label;
        g_signal_emit_by_name(button, "clicked");
        runMainLoop(400);  // the submenu slides in
    }

    GtkWidget* openPageMenu() const {
        rightClick(card(1));
        GtkWidget* menu = pageMenu();
        EXPECT_TRUE(waitFor([&] { return gtk_widget_get_mapped(menu); }));
        return menu;
    }

    std::vector<std::optional<xoj::util::Registration>> registrations;
    Lines ran;
};

TEST_F(ContextMenuSectionGtkTest, theSectionIsInBothMenusOfItsPlace) {
    add("neither", "One", {}, {});
    add("page_1");
    add("both", "Two", {}, {CommandMenu::PAGES, CommandMenu::LAYERS});
    const Lines onPages{"page__1 = win.cmd.page-1", "both = win.cmd.both"};
    EXPECT_EQ(added(pageMenu()), onPages);
    EXPECT_EQ(added(moreMenuOf(area("pages-sidebar"))), onPages);

    Lines whole = describe(pageMenu());
    ASSERT_GT(whole.size(), 5u);
    EXPECT_EQ(Lines(whole.end() - 5, whole.end()),
              (Lines{"--", onPages[0], onPages[1], "--", "Delete = win.delete-page"}));
    whole = describe(moreMenuOf(area("pages-sidebar")));
    EXPECT_EQ(Lines(whole.end() - 3, whole.end()), (Lines{"--", onPages[0], onPages[1]}));

    makeLayers("ab");
    for (size_t tab: {LAYERS_TAB, LAYERSTACK_TAB}) {
        showTab(tab);
        EXPECT_EQ(added(contextMenuOf(area("layers-sidebar"))), Lines{"both = win.cmd.both"});
        EXPECT_EQ(added(moreMenuOf(area("layers-sidebar"))), Lines{"both = win.cmd.both"});
        whole = describe(contextMenuOf(area("layers-sidebar")));
        EXPECT_EQ(Lines(whole.end() - 3, whole.end()),
                  (Lines{"both = win.cmd.both", "--", "Delete = win.layer-delete"}));
    }
}

TEST_F(ContextMenuSectionGtkTest, moreThanTheLimitGoIntoASubmenu) {
    const Lines before = describe(pageMenu());
    Lines direct;
    for (size_t i = 1; i <= ContextMenuSection::MAX_DIRECT; ++i) {
        const std::string id = std::to_string(i);
        add(id, i % 2 ? "Odd_ones" : "Even");
        direct.push_back(id + " = win.cmd." + id);
    }
    EXPECT_EQ(added(pageMenu()), direct);

    add("last", "Even");
    const Lines folded{"Plugins >", "  [Odd_ones]", "  1 = win.cmd.1", "  3 = win.cmd.3", "  5 = win.cmd.5",
                       "  --",      "  [Even]",     "  2 = win.cmd.2", "  4 = win.cmd.4", "  last = win.cmd.last"};
    EXPECT_EQ(added(pageMenu()), folded);
    EXPECT_EQ(added(moreMenuOf(area("pages-sidebar"))), folded);

    commands().setLabel("4", "Four");
    EXPECT_EQ(added(pageMenu())[8], "  Four = win.cmd.4");

    registrations.pop_back();
    direct[3] = "Four = win.cmd.4";
    EXPECT_EQ(added(pageMenu()), direct);
    registrations.clear();
    EXPECT_EQ(describe(pageMenu()), before) << "nothing is left, not even a line";
}

TEST_F(ContextMenuSectionGtkTest, anOpenMenuFollowsTheCommands) {
    add("a");
    add("switch", "One", false);
    GtkWidget* menu = openPageMenu();
    ASSERT_NE(entry(menu, "a"), nullptr);
    EXPECT_TRUE(gtk_widget_is_sensitive(entry(menu, "a")));

    commands().setEnabled("a", false);
    EXPECT_FALSE(gtk_widget_is_sensitive(entry(menu, "a")));
    commands().setEnabled("a", true);
    commands().setBlocked(true);
    EXPECT_FALSE(gtk_widget_is_sensitive(entry(menu, "a"))) << "a job";
    EXPECT_FALSE(gtk_widget_is_sensitive(entry(menu, "switch")));
    commands().setBlocked(false);
    EXPECT_TRUE(gtk_widget_is_sensitive(entry(menu, "a")));

    commands().setLabel("a", "Another");
    runMainLoop();
    EXPECT_EQ(entry(menu, "a"), nullptr);
    EXPECT_NE(entry(menu, "Another"), nullptr);

    choose(menu, "switch");
    EXPECT_EQ(ran, Lines{"switch"});
    EXPECT_EQ(commands().find("switch")->spec.checked, true);

    menu = openPageMenu();
    registrations.clear();
    runMainLoop();
    EXPECT_EQ(entry(menu, "Another"), nullptr);
    EXPECT_EQ(entry(menu, "switch"), nullptr);
    EXPECT_TRUE(gtk_widget_get_mapped(menu));
    EXPECT_NE(entry(menu, "Delete"), nullptr);
}

TEST_F(ContextMenuSectionGtkTest, anOpenSubmenuFollowsTheCommands) {
    for (size_t i = 0; i < ContextMenuSection::MAX_DIRECT + 2; ++i) {
        add("c" + std::to_string(i));
    }
    GtkWidget* menu = openPageMenu();
    choose(menu, "Plugins");
    ASSERT_NE(entry(menu, "c0"), nullptr);

    registrations.erase(registrations.begin() + 1);
    runMainLoop(400);
    EXPECT_NE(entry(menu, "c0"), nullptr) << "the submenu is still the one which is shown";
    EXPECT_EQ(entry(menu, "c1"), nullptr);
    commands().setLabel("c0", "renamed");
    runMainLoop();
    EXPECT_NE(entry(menu, "renamed"), nullptr);

    registrations.erase(registrations.begin() + 1);
    runMainLoop(400);
    EXPECT_EQ(entry(menu, "Plugins"), nullptr);
    EXPECT_NE(entry(menu, "renamed"), nullptr) << "they stand in the menu itself now, and that is shown";
    EXPECT_NE(entry(menu, "Delete"), nullptr);
    choose(menu, "renamed");
    EXPECT_EQ(ran, Lines{"c0"});
}

TEST_F(ContextMenuSectionGtkTest, theBackgroundHasNone) {
    makeLayers("ab");
    add("layer", "One", {}, {CommandMenu::LAYERS});
    GtkWidget* layersArea = area("layers-sidebar");
    rightClick(backgroundRow(layersArea));
    EXPECT_FALSE(gtk_widget_get_visible(contextMenuOf(layersArea)));
    GtkWidget* open =
            findWidget(layersArea, [](GtkWidget* w) { return GTK_IS_POPOVER_MENU(w) && gtk_widget_get_visible(w); });
    ASSERT_NE(open, nullptr);
    EXPECT_EQ(added(open), Lines{});
}

TEST_F(ContextMenuSectionGtkTest, commandsAreAddedWhileTheSidebarIsHidden) {
    control->setShowSidebar(false);
    runMainLoop(300);
    add("a");
    control->setShowSidebar(true);
    runMainLoop(300);
    showTab(PAGES_TAB);
    EXPECT_EQ(added(pageMenu()), Lines{"a = win.cmd.a"});
}

#ifdef ENABLE_PLUGINS

constexpr const char* REPORT_PAGES = R"LUA(
function initUi()
    xoj.commands.add{ id = 'pages', label = 'Say pages', contextMenu = 'pages', run = function()
        local numbers = {}
        for i, page in ipairs(xoj.document.selectedPages()) do numbers[i] = page.number end
        report(table.concat(numbers, ' '))
    end }
    xoj.commands.add{ id = 'layer', label = 'Say layer', contextMenu = { 'layers' }, run = function()
        report(xoj.document.currentPage().layerInUse.name)
    end }
end
)LUA";

TEST_F(ContextMenuSectionGtkTest, theCommandWorksOnTheChosenPages) {
    TestPlugin plugin(control.get(), REPORT_PAGES);
    plugin.initUi();
    choose(openPageMenu(), "Say pages");
    pressKey(card(1), GDK_KEY_space, GDK_CONTROL_MASK);
    pressKey(card(3), GDK_KEY_space, GDK_CONTROL_MASK);
    ASSERT_EQ(sidebar()->getSelectedPages(), (std::vector<size_t>{1, 3}));
    choose(openPageMenu(), "Say pages");
    EXPECT_EQ(plugin.output(), (Lines{"2", "2 4"}));

    // Not one of the chosen pages
    rightClick(card(2));
    choose(pageMenu(), "Say pages");
    EXPECT_EQ(plugin.output().back(), "3");

    control->setShowSidebar(false);
    runMainLoop(300);
    commands().run("test.pages");
    EXPECT_EQ(plugin.output().size(), 4u);
    EXPECT_EQ(plugin.output().back(), "3") << "the current page";
}

TEST_F(ContextMenuSectionGtkTest, theCommandWorksOnTheLayer) {
    TestPlugin plugin(control.get(), REPORT_PAGES);
    plugin.initUi();
    makeLayers("abc");
    rightClick(row(2));
    choose(contextMenuOf(area("layers-sidebar")), "Say layer");
    EXPECT_EQ(plugin.output(), Lines{"a"}) << "the lowest one: the right click made it the one in use";
}

TEST_F(ContextMenuSectionGtkTest, aPluginIsUnloadedWhileTheMenuIsOpen) {
    TestPlugin plugin(control.get(), R"LUA(
function initUi()
    for i = 1, 7 do xoj.commands.add{ id = 'c' .. i, label = 'C' .. i, contextMenu = 'pages', run = print } end
end
)LUA");
    plugin.initUi();
    GtkWidget* menu = openPageMenu();
    choose(menu, "Plugins");
    ASSERT_NE(entry(menu, "C7"), nullptr);
    {
        const PoisonFreedMemory poison;
        ASSERT_TRUE(plugin.unload());
        runMainLoop(400);
    }
    EXPECT_EQ(added(menu), Lines{});
    EXPECT_NE(entry(menu, "Delete"), nullptr) << "the menu itself is shown, not an empty submenu";
}

#endif

}  // namespace
