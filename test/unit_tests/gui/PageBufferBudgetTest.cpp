/*
 * Xournal++
 *
 * Which rendered pages are kept within a budget of memory
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include <vector>

#include <gtest/gtest.h>

#include "gui/PageBufferBudget.h"

using xoj::gui::PageBufferCost;
using Fate = xoj::gui::PageBufferFate;
using xoj::gui::planPageBuffers;
using Fates = std::vector<Fate>;

TEST(PageBufferBudget, keepsEverythingThatFits) {
    const std::vector<PageBufferCost> pages{{10, 10, 2, false}, {10, 10, 0, true}, {10, 0, 1, false}};
    EXPECT_EQ(planPageBuffers(pages, 50), (Fates{Fate::KEEP, Fate::KEEP, Fate::KEEP}));
}

TEST(PageBufferBudget, dropsTheFarthestFirstWhateverTheirOrder) {
    const std::vector<PageBufferCost> pages{{10, 0, 3, false}, {10, 0, 1, false}, {10, 0, 2, false}};
    EXPECT_EQ(planPageBuffers(pages, 20), (Fates{Fate::DROP, Fate::KEEP, Fate::KEEP}));
}

TEST(PageBufferBudget, aFartherSmallPageDoesNotTakeThePlaceOfANearerLargeOne) {
    const std::vector<PageBufferCost> pages{{10, 0, 1, false}, {30, 0, 2, false}, {1, 0, 3, false}};
    EXPECT_EQ(planPageBuffers(pages, 20), (Fates{Fate::KEEP, Fate::DROP, Fate::DROP}));
}

TEST(PageBufferBudget, visiblePagesAreKeptEvenAboveTheBudgetAndCountTowardsIt) {
    const std::vector<PageBufferCost> pages{{100, 100, 0, true}, {100, 0, 1, true}, {1, 0, 2, false}};
    EXPECT_EQ(planPageBuffers(pages, 50), (Fates{Fate::KEEP, Fate::KEEP, Fate::DROP}));

    const std::vector<PageBufferCost> counted{{30, 0, 0, true}, {10, 0, 1, false}, {10, 0, 2, false}};
    EXPECT_EQ(planPageBuffers(counted, 40), (Fates{Fate::KEEP, Fate::KEEP, Fate::DROP}));
}

TEST(PageBufferBudget, texturesGoBeforeTheBuffer) {
    const std::vector<PageBufferCost> pages{{10, 10, 1, false}, {10, 10, 2, false}};
    EXPECT_EQ(planPageBuffers(pages, 30), (Fates{Fate::KEEP, Fate::KEEP_WITHOUT_TEXTURES}));
}

TEST(PageBufferBudget, nothingToDecide) { EXPECT_TRUE(planPageBuffers({}, 0).empty()); }
