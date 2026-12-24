#include <algorithm>
#include <string>

#include <config-test.h>
#include <gtest/gtest.h>

#include "gui/menus/MenuIndex.h"

#include "filesystem.h"

using xoj::menu::acceleratorToKeys;
using xoj::menu::collectMenuCommands;
using xoj::menu::fuzzyScore;

TEST(MenuIndex, fuzzyScoreRanksSubstringAboveSubsequence) {
    EXPECT_GT(fuzzyScore("export", "Export as PDF"), fuzzyScore("expdf", "Export as PDF"));
    EXPECT_GE(fuzzyScore("expdf", "Export as PDF"), 0);
    EXPECT_LT(fuzzyScore("zzz", "Export as PDF"), 0);
    EXPECT_EQ(fuzzyScore("", "anything"), 0);
}

TEST(MenuIndex, fuzzyScoreIsCaseInsensitiveAndTokenized) {
    EXPECT_GE(fuzzyScore("PAIR pages", "Pair Pages"), 0);
    EXPECT_GE(fuzzyScore("view layout", "View › Layout Vertical"), 0);
    EXPECT_LT(fuzzyScore("pair zoom", "Pair Pages"), 0);
    // Word-start hits beat mid-word hits.
    EXPECT_GT(fuzzyScore("page", "Page Up"), fuzzyScore("page", "Homepage"));
}

TEST(MenuIndex, acceleratorToKeysSplitsModifiers) {
    EXPECT_EQ(acceleratorToKeys("<Ctrl><Shift>s"), (std::vector<std::string>{"Ctrl", "Shift", "S"}));
    EXPECT_EQ(acceleratorToKeys("F5"), (std::vector<std::string>{"F5"}));
    EXPECT_EQ(acceleratorToKeys("<Ctrl>question"), (std::vector<std::string>{"Ctrl", "?"}));
    EXPECT_TRUE(acceleratorToKeys("not-a-key").empty());
}

TEST(MenuIndex, collectsNestedCommandsWithPaths) {
    GMenu* root = g_menu_new();
    GMenu* file = g_menu_new();
    GMenu* section = g_menu_new();
    g_menu_append(section, "_Save", "win.save");
    g_menu_append(section, "Dismiss__me", "win.dismiss");
    g_menu_append_section(file, nullptr, G_MENU_MODEL(section));
    GMenu* layout = g_menu_new();
    GMenuItem* item = g_menu_item_new("_Vertical", nullptr);
    g_menu_item_set_action_and_target_value(item, "win.set-layout-vertical", g_variant_new_boolean(true));
    g_menu_append_item(layout, item);
    g_menu_append_submenu(file, "Layout", G_MENU_MODEL(layout));
    g_menu_append_submenu(root, "_File", G_MENU_MODEL(file));

    auto cmds = collectMenuCommands(G_MENU_MODEL(root));
    ASSERT_EQ(cmds.size(), 3u);
    EXPECT_EQ(cmds[0].label, "Save");
    EXPECT_EQ(cmds[0].path, "File");
    EXPECT_EQ(cmds[1].label, "Dismiss_me");
    EXPECT_EQ(cmds[2].label, "Vertical");
    EXPECT_EQ(cmds[2].path, "File › Layout");
    EXPECT_EQ(cmds[2].detailedAction, "win.set-layout-vertical(true)");

    g_object_unref(item);
    g_object_unref(layout);
    g_object_unref(section);
    g_object_unref(file);
    g_object_unref(root);
}

TEST(MenuIndex, commandInSeveralMenusIsListedOnceWithItsSearchWords) {
    GMenu* root = g_menu_new();
    g_menu_append(root, "Turn…", "win.turn");
    g_menu_append(root, "Other", "win.other");
    GMenuItem* item = g_menu_item_new("_Turn…", "win.turn");
    g_menu_item_set_attribute(item, "search-words", "s", "rotate");
    g_menu_append_item(root, item);
    g_menu_append(root, "Turn…", "win.turn");
    g_menu_append(root, "Under another name", "win.turn");

    const auto cmds = collectMenuCommands(G_MENU_MODEL(root));
    ASSERT_EQ(cmds.size(), 3u);
    EXPECT_EQ(cmds[0].label, "Turn…");
    EXPECT_EQ(cmds[0].searchWords, "rotate");
    EXPECT_EQ(cmds[1].label, "Other");
    EXPECT_EQ(cmds[1].order, 1u);
    EXPECT_EQ(cmds[2].label, "Under another name");
    g_object_unref(item);
    g_object_unref(root);
}

TEST(MenuIndex, resizeAndRotateIsFoundByWhatPeopleCallIt) {
    GtkBuilder* builder = gtk_builder_new();
    const std::string file = (fs::path(PROJECT_SOURCE_DIR) / "ui" / "mainmenubar.xml").string();
    ASSERT_TRUE(gtk_builder_add_from_file(builder, file.c_str(), nullptr));
    std::vector<xoj::menu::MenuCommand> cmds;
    GSList* objects = gtk_builder_get_objects(builder);
    for (GSList* o = objects; o; o = o->next) {
        if (G_IS_MENU_MODEL(o->data)) {
            for (auto& c: collectMenuCommands(G_MENU_MODEL(o->data))) {
                if (c.action == "win.paper-format" && !c.searchWords.empty()) {
                    cmds.push_back(std::move(c));
                }
            }
        }
    }
    g_slist_free(objects);
    g_object_unref(builder);
    ASSERT_FALSE(cmds.empty());
    EXPECT_EQ(cmds[0].label, "Resize and Rotate Page…");
    for (const char* query: {"size", "format", "paper format", "resize", "rotate", "aspect ratio", "transform"}) {
        const std::string q = query;
        const int words = 1 + static_cast<int>(std::count(q.begin(), q.end(), ' '));
        EXPECT_GE(fuzzyScore(q, cmds[0].label + " " + cmds[0].searchWords), 100 * words) << query;
    }
}

TEST(MenuIndex, colorFillOpacityAndLaserPointerAreInTheMenu) {
    GtkBuilder* builder = gtk_builder_new();
    const std::string file = (fs::path(PROJECT_SOURCE_DIR) / "ui" / "mainmenubar.xml").string();
    ASSERT_TRUE(gtk_builder_add_from_file(builder, file.c_str(), nullptr));
    const auto cmds = collectMenuCommands(G_MENU_MODEL(gtk_builder_get_object(builder, "menubar")));
    g_object_unref(builder);

    struct Case {
        const char* detailedAction;
        std::vector<std::string> queries;
    };
    const Case cases[] = {
            {"win.select-color", {"select color", "colour", "custom color"}},
            {"win.tool-fill-opacity", {"fill opacity", "transparency", "alpha"}},
            {"win.select-tool(uint64 22)", {"laser pointer", "presentation"}},
            {"win.select-tool(uint64 23)", {"laser highlighter", "laser pointer", "presentation"}},
    };
    for (const auto& c: cases) {
        const auto it = std::find_if(cmds.begin(), cmds.end(),
                                     [&](const auto& cmd) { return cmd.detailedAction == c.detailedAction; });
        ASSERT_NE(it, cmds.end()) << c.detailedAction;
        for (const auto& q: c.queries) {
            const int words = 1 + static_cast<int>(std::count(q.begin(), q.end(), ' '));
            EXPECT_GE(fuzzyScore(q, it->matchLabel + " " + it->searchWords), 100 * words)
                    << c.detailedAction << " " << q;
        }
    }
}

TEST(MenuIndex, escapedUserTextKeepsItsUnderscores) {
    for (const std::string name: {"a_b", "_a", "a__b", "a_", "plain"}) {
        GMenu* menu = g_menu_new();
        g_menu_append(menu, xoj::menu::escapeMnemonic(name).c_str(), "win.x");
        const auto cmds = collectMenuCommands(G_MENU_MODEL(menu));
        ASSERT_EQ(cmds.size(), 1u);
        EXPECT_EQ(cmds[0].label, name);
        g_object_unref(menu);
    }
}
