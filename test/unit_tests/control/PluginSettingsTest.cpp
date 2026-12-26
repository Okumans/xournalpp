/*
 * Xournal++
 *
 * PluginSettings: where the settings of plugins are kept, its limits, and when settings.xml is written
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <iterator>
#include <string>

#include <gtest/gtest.h>

#include "control/settings/Settings.h"
#include "plugin/PluginSettings.h"

#include "SaveTestUtils.h"
#include "filesystem.h"

using xoj::plugin::PluginSettings;
using xoj::test::TempDir;
using Result = PluginSettings::Result;

namespace {

std::string fileText(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

}  // namespace

TEST(PluginSettingsStore, writesOnceAndLosesNothingWhenClosedRightAfter) {
    TempDir dir("xopp_plugin_settings_write");
    const fs::path file = dir.path / "settings.xml";
    {
        Settings settings(file);
        ASSERT_TRUE(settings.load());
        const std::string before = fileText(file);
        PluginSettings own(settings, "counter");
        for (int i = 1; i <= 1000; ++i) {
            ASSERT_EQ(own.set("count", std::to_string(i)), Result::CHANGED);
        }
        EXPECT_EQ(fileText(file), before) << "the file is written later, not at each call";
        EXPECT_TRUE(settings.isDirty());
    }  // closed at once
    Settings settings(file);
    ASSERT_TRUE(settings.load());
    EXPECT_EQ(PluginSettings(settings, "counter").get("count"), "1000");
}

TEST(PluginSettingsStore, readingAddsNothingAndRemovingLeavesNothing) {
    TempDir dir("xopp_plugin_settings_read");
    Settings settings(dir.path / "settings.xml");
    PluginSettings own(settings, "p");
    EXPECT_FALSE(own.get("a"));
    EXPECT_TRUE(own.names().empty());
    EXPECT_FALSE(own.remove("a"));
    EXPECT_TRUE(settings.getCustomElement("pluginSettings").children().empty());
    EXPECT_FALSE(settings.isDirty());

    EXPECT_EQ(own.set("a", "1"), Result::CHANGED);
    EXPECT_EQ(own.set("a", "1"), Result::UNCHANGED);
    EXPECT_TRUE(own.remove("a"));
    EXPECT_TRUE(settings.getCustomElement("pluginSettings").children().empty());
}

TEST(PluginSettingsStore, eachPluginHasItsOwn) {
    TempDir dir("xopp_plugin_settings_each");
    Settings settings(dir.path / "settings.xml");
    PluginSettings a(settings, "a");
    PluginSettings b(settings, "b");
    a.set("x", "1");
    b.set("x", "2");
    b.set("y", "3");
    EXPECT_EQ(a.get("x"), "1");
    EXPECT_EQ(b.names(), (std::vector<std::string>{"x", "y"}));
    a.remove("x");
    EXPECT_EQ(b.get("x"), "2");
}

TEST(PluginSettingsStore, limits) {
    TempDir dir("xopp_plugin_settings_limits");
    Settings settings(dir.path / "settings.xml");
    PluginSettings own(settings, "p");

    EXPECT_TRUE(PluginSettings::isName(std::string(PluginSettings::MAX_NAME_BYTES, 'n')));
    EXPECT_FALSE(PluginSettings::isName(std::string(PluginSettings::MAX_NAME_BYTES + 1, 'n')));
    EXPECT_FALSE(PluginSettings::isName(""));
    EXPECT_FALSE(PluginSettings::isName("a\x01"));
    EXPECT_FALSE(PluginSettings::isName("\xff"));

    const std::string full(PluginSettings::MAX_VALUE_BYTES, 'v');
    EXPECT_EQ(own.set("a", full + "v"), Result::TOO_LARGE);
    size_t stored = 0;
    while (own.set("n" + std::to_string(stored), full) == Result::CHANGED) {
        ++stored;
        ASSERT_LT(stored, 100u);
    }
    EXPECT_EQ(stored, PluginSettings::MAX_TOTAL_BYTES / full.size() - 1) << "the names count too";
    EXPECT_EQ(own.set("n0", std::string("short")), Result::CHANGED) << "making room is always possible";
    EXPECT_EQ(own.set("n" + std::to_string(stored), full), Result::CHANGED);

    EXPECT_EQ(PluginSettings(settings, "bad\x01").set("a", "1"), Result::BAD_PLUGIN_ID);
}

TEST(PluginSettingsStore, anotherTypeIsKeptAndReadAsBroken) {
    TempDir dir("xopp_plugin_settings_type");
    Settings settings(dir.path / "settings.xml");
    settings.getCustomElement("pluginSettings").child("p").setInt("edited", 3);
    PluginSettings own(settings, "p");
    EXPECT_EQ(own.get("edited"), "");
    int value = 0;
    EXPECT_TRUE(settings.getCustomElement("pluginSettings").child("p").getInt("edited", value));
    EXPECT_EQ(value, 3);
}
