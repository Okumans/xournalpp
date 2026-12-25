/*
 * Xournal++
 *
 * Settings tell their subscribers what has changed
 *
 * @license GNU GPLv2 or later
 */

#include <vector>

#include <gtest/gtest.h>
#include <unistd.h>

#include "control/settings/RecolorParameters.h"
#include "control/settings/Settings.h"
#include "control/settings/SettingsListeners.h"

#include "filesystem.h"

namespace {

using G = SettingsGroup;

void pump() {
    while (g_main_context_iteration(nullptr, false)) {}
}

class SettingsChanges: public ::testing::Test {
protected:
    void SetUp() override {
        file = fs::temp_directory_path() / ("xoj-settings-listeners-" + std::to_string(getpid()) + ".xml");
        fs::remove(file);
        settings = std::make_unique<Settings>(file);
        settings->load();
        all = settings->onChange(static_cast<G>(~0U), [this](G g) { seen.push_back(g); });
    }
    void TearDown() override {
        settings.reset();
        fs::remove(file);
    }

    fs::path file;
    std::unique_ptr<Settings> settings;
    std::vector<G> seen;
    xoj::util::Registration all;
};

TEST_F(SettingsChanges, loadingIsNoChange) {
    pump();
    EXPECT_TRUE(seen.empty());
}

TEST_F(SettingsChanges, aTransactionIsReportedOnceAtItsEnd) {
    settings->transactionStart();
    settings->setShowPageShadow(!settings->isShowPageShadow());
    settings->setAutosaveTimeout(settings->getAutosaveTimeout() + 1);
    settings->setSidebarNumberingStyle(SidebarNumberingStyle::NONE);
    pump();
    settings->deliverChanges();
    EXPECT_TRUE(seen.empty()) << "nothing until the batch is complete";
    settings->transactionEnd();
    ASSERT_EQ(seen.size(), 1U);
    EXPECT_EQ(seen[0], G::PageLook | G::Autosave | G::SidebarLook);
    pump();
    EXPECT_EQ(seen.size(), 1U);
}

TEST_F(SettingsChanges, changesOutsideATransactionAreReportedTogetherWhenIdle) {
    settings->setAddVerticalSpace(!settings->getAddVerticalSpace());
    settings->setUnlimitedScrolling(!settings->getUnlimitedScrolling());
    settings->setAddHorizontalSpaceAmountLeft(settings->getAddHorizontalSpaceAmountLeft() + 10);
    EXPECT_TRUE(seen.empty());
    pump();
    EXPECT_EQ(seen, std::vector<G>{G::ScrollSpace});
}

TEST_F(SettingsChanges, aValueSetToItselfIsNoChange) {
    settings->setShowPageShadow(settings->isShowPageShadow());
    settings->setAddVerticalSpace(settings->getAddVerticalSpace());
    settings->setPairsOffset(settings->getPairsOffset());
    RecolorParameters same = settings->getRecolorParameters();
    settings->setRecolorParameters(std::move(same));
    pump();
    EXPECT_TRUE(seen.empty());
}

TEST_F(SettingsChanges, aSubscriberGetsOnlyItsGroups) {
    std::vector<G> sidebar;
    auto sub = settings->onChange(G::SidebarLook, [&](G g) { sidebar.push_back(g); });
    settings->setShowPageShadow(!settings->isShowPageShadow());
    settings->deliverChanges();
    EXPECT_TRUE(sidebar.empty());
    auto recolor = settings->getRecolorParameters();
    recolor.recolorizeSidebarMiniatures = !recolor.recolorizeSidebarMiniatures;
    settings->setRecolorParameters(std::move(recolor));
    settings->deliverChanges();
    EXPECT_EQ(sidebar, std::vector<G>{G::SidebarLook});
}

TEST_F(SettingsChanges, subscriptionsEndWithTheirObjectAndMayOutliveTheSettings) {
    int calls = 0;
    {
        auto sub = settings->onChange(G::Dpi, [&](G) { ++calls; });
    }
    settings->setDisplayDpi(123);
    settings->deliverChanges();
    EXPECT_EQ(calls, 0);

    auto outlives = settings->onChange(G::Dpi, [&](G) { ++calls; });
    all.reset();
    settings->setDisplayDpi(124);
    settings.reset();  // A change is still waiting: it is dropped
    pump();
    EXPECT_EQ(calls, 0);
    outlives.reset();
}

TEST_F(SettingsChanges, aSubscriberMayUnsubscribeAndChangeSettings) {
    xoj::util::Registration second;
    int secondCalls = 0;
    std::vector<G> first;
    auto sub = settings->onChange(G::Dpi | G::Autosave, [&](G g) {
        first.push_back(g);
        second.reset();
        if (intersects(g, G::Dpi)) {
            settings->setAutosaveEnabled(!settings->isAutosaveEnabled());
        }
    });
    second = settings->onChange(G::Dpi, [&](G) { ++secondCalls; });
    settings->setDisplayDpi(200);
    settings->deliverChanges();
    EXPECT_EQ(secondCalls, 0);
    pump();
    EXPECT_EQ(first, (std::vector<G>{G::Dpi, G::Autosave}));
}

}  // namespace
