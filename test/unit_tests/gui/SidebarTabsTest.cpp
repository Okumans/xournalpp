/*
 * Xournal++
 *
 * The registry of the tabs of the sidebar
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "gui/sidebar/AbstractSidebarPage.h"
#include "gui/sidebar/SidebarTabs.h"
#include "gui/sidebar/TabRow.h"
#include "util/Util.h"

using xoj::util::Registration;
using Names = std::vector<std::string>;

namespace {

SidebarTab makeTab(const std::string& id, CommandPlace place = {}) { return {id, id, "icon", place, {}}; }

struct Recorder: SidebarTabListener {
    void tabAdded(const SidebarTab& tab) override { heard.push_back("+" + tab.id); }
    void tabRemoved(const SidebarTab& tab) override { heard.push_back("-" + tab.id); }
    Names heard;
};

Names idsOf(const SidebarTabs& tabs) {
    Names ids;
    for (const auto& tab: tabs.getTabs()) {
        ids.push_back(tab->id);
    }
    return ids;
}

}  // namespace

TEST(SidebarTabsTest, theyAreInTheOrderOfTheirPlace) {
    SidebarTabs tabs;
    const auto later = tabs.add(makeTab("later"));
    auto b = tabs.add(makeTab("b", {CommandPlace::LOADING, 1}));
    const auto a1 = tabs.add(makeTab("a1", {CommandPlace::LOADING, 0}));
    const auto a2 = tabs.add(makeTab("a2", {CommandPlace::LOADING, 0}));
    const auto builtIn = tabs.add(makeTab("pages", {CommandPlace::BUILT_IN}));
    const Names all{"pages", "a1", "a2", "b", "later"};
    EXPECT_EQ(idsOf(tabs), all);

    b.reset();
    EXPECT_EQ(idsOf(tabs), (Names{"pages", "a1", "a2", "later"}));
    b = tabs.add(makeTab("b", {CommandPlace::LOADING, 1}));
    EXPECT_EQ(idsOf(tabs), all) << "one which is added again has its old place";
}

TEST(SidebarTabsTest, anIdIsTakenOnce) {
    SidebarTabs tabs;
    EXPECT_FALSE(tabs.add(makeTab("")));
    auto first = tabs.add(makeTab("a"));
    ASSERT_TRUE(first);
    EXPECT_FALSE(tabs.add(makeTab("a")));
    EXPECT_EQ(idsOf(tabs), Names{"a"});
    first.reset();
    EXPECT_TRUE(tabs.add(makeTab("a")));
}

TEST(SidebarTabsTest, aListenerHearsOfChangesUntilItLeaves) {
    SidebarTabs tabs;
    const auto before = tabs.add(makeTab("before"));
    Recorder recorder;
    Registration listening = tabs.listen(recorder);
    auto a = tabs.add(makeTab("a"));
    a.reset();
    listening.reset();
    const auto b = tabs.add(makeTab("b"));
    EXPECT_EQ(recorder.heard, (Names{"+a", "-a"}));
}

TEST(SidebarTabsTest, registrationsMayOutliveTheRegistry) {
    Recorder recorder;
    std::optional<Registration> tab;
    Registration listening;
    {
        SidebarTabs tabs;
        listening = tabs.listen(recorder);
        tab = tabs.add(makeTab("a"));
    }
    tab.reset();
    EXPECT_EQ(recorder.heard, Names{"+a"});
}

TEST(SidebarTabRow, whatFits) {
    using Tabs = std::vector<size_t>;
    using xoj::sidebar::tabsWhichFit;
    const std::vector<int> five(5, 30);  // 158 with the spaces, 32 for each one before the menu
    EXPECT_EQ(tabsWhichFit(five, 2, 20, 158, 0), (Tabs{0, 1, 2, 3, 4})) << "the menu needs no room if all fit";
    EXPECT_EQ(tabsWhichFit(five, 2, 20, 157, 0), (Tabs{0, 1, 2, 3}));
    EXPECT_EQ(tabsWhichFit(five, 2, 20, 148, 0), (Tabs{0, 1, 2, 3}));
    EXPECT_EQ(tabsWhichFit(five, 2, 20, 147, 0), (Tabs{0, 1, 2}));
    EXPECT_EQ(tabsWhichFit(five, 2, 20, 147, 4), (Tabs{0, 1, 4})) << "the open one takes the last place";
    EXPECT_EQ(tabsWhichFit(five, 2, 20, 147, 3), (Tabs{0, 1, 3}));
    EXPECT_EQ(tabsWhichFit(five, 2, 20, 147, 1), (Tabs{0, 1, 2}));
    EXPECT_EQ(tabsWhichFit(five, 2, 20, 52, 3), (Tabs{3}));
    EXPECT_EQ(tabsWhichFit(five, 2, 20, 0, 3), (Tabs{3})) << "also without room";
    EXPECT_EQ(tabsWhichFit(five, 2, 20, 0, npos), Tabs{});
    EXPECT_EQ(tabsWhichFit({}, 2, 20, 0, npos), Tabs{});
    EXPECT_EQ(tabsWhichFit({30, 80, 30, 30}, 2, 20, 120, 3), (Tabs{0, 3})) << "no gaps are filled from behind";
}
