/*
 * Xournal++
 *
 * The rows of a list, and what has to change for new ones
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <map>
#include <numeric>
#include <optional>
#include <random>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "gui/widgets/ListContents.h"

using namespace xoj::gui;

namespace {
using Ids = std::vector<int>;

std::vector<std::optional<size_t>> placesOf(const Ids& before, const Ids& after) {
    std::map<int, size_t> places;
    for (size_t i = 0; i < before.size(); ++i) {
        places.emplace(before[i], i);
    }
    std::vector<std::optional<size_t>> result;
    for (int id: after) {
        const auto it = places.find(id);
        result.push_back(it == places.end() ? std::nullopt : std::optional(it->second));
    }
    return result;
}

Ids apply(Ids list, const Ids& after, const std::vector<ListChange>& changes) {
    for (auto c = changes.rbegin(); c != changes.rend(); ++c) {
        const auto at = list.begin() + static_cast<std::ptrdiff_t>(c->at);
        const auto next = list.erase(at, at + static_cast<std::ptrdiff_t>(c->count));
        const auto from = after.begin() + static_cast<std::ptrdiff_t>(c->newAt);
        list.insert(next, from, from + static_cast<std::ptrdiff_t>(c->newCount));
    }
    return list;
}

std::vector<ListChange> changesOf(const Ids& before, const Ids& after, size_t most = 100,
                                  std::optional<size_t> anchor = {}) {
    const auto changes = findListChanges(before.size(), placesOf(before, after), most, anchor);
    EXPECT_EQ(apply(before, after, changes), after);
    return changes;
}

ListRow makeRow(const std::string& id) {
    ListRow row;
    row.id = id;
    row.label = id;
    return row;
}
}  // namespace

TEST(ListContentsTest, onlyWhatDiffersIsReplaced) {
    using Changes = std::vector<ListChange>;
    EXPECT_EQ(changesOf({1, 2, 3}, {1, 2, 3}), Changes{});
    EXPECT_EQ(changesOf({1, 2, 3}, {1, 4, 2, 3}), (Changes{{1, 0, 1, 1}}));
    EXPECT_EQ(changesOf({1, 2, 3}, {1, 3}), (Changes{{1, 1, 1, 0}}));
    EXPECT_EQ(changesOf({}, {1, 2}), (Changes{{0, 0, 0, 2}}));
    EXPECT_EQ(changesOf({1, 2}, {}), (Changes{{0, 2, 0, 0}}));
    EXPECT_EQ(changesOf({1, 2, 3, 4}, {4, 1, 2, 3}).size(), 2u) << "one row has moved";
}

TEST(ListContentsTest, anyListBecomesAnyOther) {
    std::mt19937 random(5);
    for (int round = 0; round < 3000; ++round) {
        Ids before(random() % 12);
        std::iota(before.begin(), before.end(), 0);
        Ids after(before);
        after.push_back(100);
        after.push_back(101);
        std::shuffle(after.begin(), after.end(), random);
        after.resize(random() % (after.size() + 1));
        std::optional<size_t> anchor;
        if (!before.empty() && random() % 2) {
            anchor = random() % before.size();
        }
        changesOf(before, after, random() % 4, anchor);
    }
}

TEST(ListContentsTest, withTooManyChangesTheAnchorStays) {
    Ids before(1000);
    std::iota(before.begin(), before.end(), 0);
    Ids after;
    for (int id: before) {  // Every other row is another one, but not this
        after.push_back(id % 2 && id != 501 ? id + 5000 : id);
    }
    const auto changes = changesOf(before, after, 100, 501);
    EXPECT_LE(changes.size(), 2u);
    for (const ListChange& c: changes) {
        EXPECT_TRUE(501 < c.at || 501 >= c.at + c.count);
    }
    EXPECT_LE(changesOf(before, after, 100).size(), 2u) << "without an anchor";
}

TEST(ListContentsTest, theMarkedRowGoesWithItsId) {
    ListContents contents;
    int told = 0;
    contents.setRows({makeRow("a"), makeRow("b")});
    contents.changed = [&] { ++told; };
    contents.select("b");
    EXPECT_EQ(told, 1);
    EXPECT_EQ(contents.takeRowToShow(), "b");
    EXPECT_EQ(contents.takeRowToShow(), "") << "once";
    contents.setRows({makeRow("b"), makeRow("c")}, 7);
    EXPECT_EQ(contents.getSelected(), "b");
    EXPECT_EQ(contents.getNotShown(), 7u);
    EXPECT_EQ(contents.find("c"), 1u);
    EXPECT_EQ(contents.find("a"), std::nullopt);
    contents.setRows({makeRow("c")});
    EXPECT_EQ(contents.getSelected(), "");
    contents.select("b");
    EXPECT_EQ(contents.getSelected(), "") << "there is no such row";
}
