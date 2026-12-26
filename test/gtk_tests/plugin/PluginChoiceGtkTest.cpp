/*
 * Xournal++
 *
 * Which plugins are on for the settings, and what the plugin manager writes into them
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <set>
#include <string>

#include <gtest/gtest.h>

#include "control/settings/Settings.h"
#include "plugin/PluginController.h"
#include "util/PathUtil.h"
#include "util/StringUtils.h"

#include "InstalledPluginFixture.h"
#include "PluginManagerDriver.h"

#ifdef ENABLE_PLUGINS

namespace {

class PluginChoiceTest: public InstalledPluginTest {
protected:
    static std::string mixName(bool byDefault, bool listedOn, bool listedOff) {
        return std::string("p") + (byDefault ? "1" : "0") + (listedOn ? "1" : "0") + (listedOff ? "1" : "0");
    }
    static std::string pathOf(const std::string& name) {
        return (Util::getConfigSubfolder("plugins") / name).string();
    }
    /// The paths in a list of the settings
    static std::set<std::string> listed(const std::string& list) {
        std::set<std::string> result;
        for (const std::string& entry: StringUtils::split(list, ',')) {
            if (!entry.empty()) {
                result.insert(entry);
            }
        }
        return result;
    }
    /// The plugins which ran their initUi()
    std::set<std::string> running() const {
        const Lines lines = output();
        return {lines.begin(), lines.end()};
    }
    Settings* settings() const { return control->getSettings(); }
    PluginManagerDriver manager() const { return PluginManagerDriver(control.get()); }
};

TEST_F(PluginChoiceTest, theSettingsDecideWhichPluginsAreOn) {
    std::string listedOn = "/nowhere/else/p000,";
    std::string listedOff = "/nowhere/else/p100,";
    std::set<std::string> expected;
    for (bool byDefault: {false, true}) {
        for (bool on: {false, true}) {
            for (bool off: {false, true}) {
                const std::string name = mixName(byDefault, on, off);
                addPlugin(name, "function initUi() report('" + name + "') end", "", byDefault);
                if (on) {
                    listedOn += pathOf(name) + ",";
                }
                if (off) {
                    listedOff += pathOf(name) + ",";
                }
                // The disabled list has the last word
                if (!off && (on || byDefault)) {
                    expected.insert(name);
                }
            }
        }
    }
    start([&](Settings& s) {
        s.setPluginEnabled(listedOn);
        s.setPluginDisabled(listedOff);
    });
    EXPECT_EQ(running(), expected);
}

TEST_F(PluginChoiceTest, theManagerWritesOnlyWhatDiffersFromTheDefault) {
    addPlugin("offoff", "", "", false);
    addPlugin("offon", "", "", false);
    addPlugin("onon", "", "", true);
    addPlugin("onoff", "", "", true);
    start();
    auto dialog = manager();
    dialog.setOn("offon", true);
    dialog.setOn("onoff", false);
    dialog.apply();
    EXPECT_EQ(listed(settings()->getPluginEnabled()), (std::set<std::string>{pathOf("offon")}));
    EXPECT_EQ(listed(settings()->getPluginDisabled()), (std::set<std::string>{pathOf("onoff")}));
}

/// T92: the manager showed what was running, and a second visit wrote that back over the saved choice
TEST_F(PluginChoiceTest, aSecondChangeKeepsTheFirstOne) {
    addPlugin("first", "", "", true);
    addPlugin("second", "", "", true);
    start();
    {
        auto dialog = manager();
        dialog.setOn("first", false);
        dialog.apply();
    }
    {
        auto dialog = manager();
        EXPECT_FALSE(dialog.isOn("first")) << "the manager shows the saved choice";
        dialog.setOn("second", false);
        dialog.apply();
    }
    EXPECT_EQ(listed(settings()->getPluginDisabled()), (std::set<std::string>{pathOf("first"), pathOf("second")}));
}

}  // namespace
#endif
