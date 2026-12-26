/*
 * Xournal++
 *
 * What settings.xml holds that this version does not know must still be there after a save: <data> trees are where the
 * settings of plugins live, also of plugins which are not installed, and of a newer version
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <string>

#include <gtest/gtest.h>

#include "control/settings/Settings.h"

#include "SaveTestUtils.h"
#include "filesystem.h"

using xoj::test::TempDir;

namespace {

/// A file as a newer version may write it: a property and elements this one does not know, and trees of plugins
const char* const NEWER_FILE = R"XML(<?xml version="1.0" encoding="UTF-8"?>
<settings>
  <property name="aPropertyOfTheFuture" value="7"/>
  <aTagOfTheFuture value="7"/>
  <data name="treeOfTheFuture">
    <attribute name="text" type="string" value="kept &quot;as is&quot; &amp; &#10;with a new line"/>
    <data name="deeper">
      <attribute name="flag" type="boolean" value="true"/>
      <data name="deepest">
        <attribute name="number" type="int" value="-5"/>
      </data>
    </data>
  </data>
  <data name="pluginSettings">
    <data name="not-installed">
      <attribute name="greeting" type="string" value="&quot;hi \u0001 there&quot;"/>
      <attribute name="broken" type="string" value="{not json"/>
    </data>
  </data>
</settings>
)XML";

std::string stringOf(Settings& settings, const std::string& tree, const std::string& child, const std::string& name) {
    std::string value = "(missing)";
    settings.getCustomElement(tree).child(child).getString(name, value);
    return value;
}

}  // namespace

TEST(SettingsUnknownData, treesSurviveLoadAndSave) {
    TempDir dir("xopp_plugin_settings_unknown");
    const fs::path file = dir.path / "settings.xml";
    std::ofstream(file, std::ios::binary) << NEWER_FILE;

    for (int round = 0; round < 2; ++round) {
        Settings settings(file);
        ASSERT_TRUE(settings.load());

        std::string text;
        ASSERT_TRUE(settings.getCustomElement("treeOfTheFuture").getString("text", text));
        EXPECT_EQ(text, "kept \"as is\" & \nwith a new line");
        bool flag = false;
        EXPECT_TRUE(settings.getCustomElement("treeOfTheFuture").child("deeper").getBool("flag", flag));
        EXPECT_TRUE(flag);
        int number = 0;
        EXPECT_TRUE(
                settings.getCustomElement("treeOfTheFuture").child("deeper").child("deepest").getInt("number", number));
        EXPECT_EQ(number, -5);
        EXPECT_EQ(stringOf(settings, "pluginSettings", "not-installed", "greeting"), "\"hi \\u0001 there\"");
        EXPECT_EQ(stringOf(settings, "pluginSettings", "not-installed", "broken"), "{not json");

        settings.save();
    }
}
