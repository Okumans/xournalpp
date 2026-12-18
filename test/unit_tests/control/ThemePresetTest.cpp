#include <fstream>
#include <string>

#include <gtest/gtest.h>

#include "control/settings/PageTemplateSettings.h"
#include "control/settings/Settings.h"
#include "control/settings/ThemePreset.h"

namespace {
auto tempDir(const char* name) -> fs::path {
    fs::path dir = fs::temp_directory_path() / (std::string("xournalpp-test-units_") + name);
    fs::remove_all(dir);
    fs::create_directories(dir);
    return dir;
}
}  // namespace

TEST(ThemePresetTest, builtinPresets) {
    auto presets = ThemePresets::builtinPresets();
    ASSERT_EQ(presets.size(), 2U);
    EXPECT_EQ(presets[0].name, "dark");
    EXPECT_EQ(presets[0].pageColor, Color(0xff2e3440U));
    EXPECT_EQ(presets[0].betweenPagesColor, Color(0xff1b1b1eU));
    EXPECT_EQ(presets[0].pageBorderColor, Color(0xff99c1f1U));
    EXPECT_TRUE(presets[0].pageBorderUsesAccent);
    EXPECT_EQ(presets[1].name, "light");
    EXPECT_EQ(presets[1].pageColor, Colors::white);
    EXPECT_EQ(presets[1].pageBorderColor, Color(0xff3584e4U));
}

TEST(ThemePresetTest, pageBorderUsesAccentOnlyWhenAvailable) {
    auto dark = ThemePresets::builtinPresets()[0];
    EXPECT_EQ(ThemePresets::resolvePageBorder(dark, std::nullopt), Color(0xff99c1f1U));
    EXPECT_EQ(ThemePresets::resolvePageBorder(dark, Color(0xff112233U)), Color(0xff112233U));
    dark.pageBorderUsesAccent = false;
    EXPECT_EQ(ThemePresets::resolvePageBorder(dark, Color(0xff112233U)), Color(0xff99c1f1U));
}

TEST(ThemePresetTest, serializeParseRoundTrip) {
    ThemePreset p;
    p.name = "Mé thème €";
    p.betweenPagesColor = Color(0xff010203U);
    p.pageColor = Color(0xff0a0b0cU);
    p.pageBorderColor = Color(0xff102030U);
    p.pageBorderUsesAccent = true;
    p.selectionMarkerColor = Color(0xffaabbccU);
    p.palette = fs::absolute(fs::temp_directory_path() / "palettes" / "pal_test.gpl");  // absolute on every platform
    p.variant = THEME_VARIANT_FORCE_DARK;
    auto parsed = ThemePresets::parse(ThemePresets::serialize(p));
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(*parsed, p);

    p.variant = std::nullopt;
    p.palette = "xournalpp-dark.gpl";
    parsed = ThemePresets::parse(ThemePresets::serialize(p));
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(*parsed, p);
}

TEST(ThemePresetTest, parseRejectsGarbage) {
    EXPECT_FALSE(ThemePresets::parse("").has_value());
    EXPECT_FALSE(ThemePresets::parse("hello\nname=x\n").has_value());
    EXPECT_FALSE(ThemePresets::parse("xoj/themepreset\nbetweenPages=#000000\n").has_value());  // no name
}

TEST(ThemePresetTest, fileNamesAreDistinctAndSafe) {
    EXPECT_NE(ThemePresets::fileNameFor("Foo"), ThemePresets::fileNameFor("foo"));
    EXPECT_NE(ThemePresets::fileNameFor("a/b"), ThemePresets::fileNameFor("a_b"));
    const std::string name = ThemePresets::fileNameFor("../x y");
    EXPECT_EQ(name.find('/'), std::string::npos);
    EXPECT_EQ(name.find(' '), std::string::npos);
}

TEST(ThemePresetTest, saveLoadDeleteUserPresets) {
    fs::path dir = tempDir("ThemePresetTest_saveLoadDelete");
    ThemePreset a = ThemePresets::builtinPresets()[0];
    a.name = "Beta";
    a.builtin = false;
    ThemePreset b = a;
    b.name = "alpha";
    b.pageColor = Color(0xff123456U);

    EXPECT_TRUE(ThemePresets::saveUserPreset(dir, a));
    EXPECT_TRUE(ThemePresets::saveUserPreset(dir, b));
    // Stray files are ignored
    { std::ofstream(dir / "junk.ini") << "not a preset"; }

    auto loaded = ThemePresets::loadUserPresets(dir);
    ASSERT_EQ(loaded.size(), 2U);
    EXPECT_EQ(loaded[0], b);  // sorted by name
    EXPECT_EQ(loaded[1], a);

    EXPECT_TRUE(ThemePresets::deleteUserPreset(dir, "Beta"));
    EXPECT_FALSE(ThemePresets::deleteUserPreset(dir, "Beta"));
    EXPECT_EQ(ThemePresets::loadUserPresets(dir).size(), 1U);
    EXPECT_TRUE(ThemePresets::loadUserPresets(dir / "missing").empty());
    fs::remove_all(dir);
}

TEST(ThemePresetTest, applyCopiesValuesIntoSettings) {
    fs::path dir = tempDir("ThemePresetTest_apply");
    Settings settings(dir / "settings.xml");
    const auto dark = ThemePresets::builtinPresets()[0];
    const Color accent(0xff0a0b0cU);

    ThemePresets::apply(settings, dark, accent);
    EXPECT_EQ(settings.getBackgroundColor(), dark.betweenPagesColor);
    EXPECT_EQ(settings.getPageTemplateSettings().getBackgroundColor(), dark.pageColor);
    EXPECT_EQ(settings.getBorderColor(), accent);
    EXPECT_EQ(settings.getSelectionColor(), dark.selectionMarkerColor);
    EXPECT_EQ(settings.getColorPaletteSetting().filename(), "xournalpp-dark.gpl");
    EXPECT_EQ(settings.getThemeVariant(), THEME_VARIANT_FORCE_DARK);
    EXPECT_EQ(settings.getThemePresetName(), "dark");
    EXPECT_TRUE(ThemePresets::matches(settings, dark, accent));
    EXPECT_FALSE(ThemePresets::matches(settings, ThemePresets::builtinPresets()[1], accent));

    // Without accent: the fallback color; the variant can be left alone
    ThemePresets::apply(settings, ThemePresets::builtinPresets()[1], std::nullopt, false);
    EXPECT_EQ(settings.getBorderColor(), Color(0xff3584e4U));
    EXPECT_EQ(settings.getThemeVariant(), THEME_VARIANT_FORCE_DARK);
    EXPECT_EQ(settings.getPageTemplateSettings().getBackgroundColor(), Colors::white);
    fs::remove_all(dir);
}

TEST(ThemePresetTest, fromSettingsAndPersistence) {
    fs::path dir = tempDir("ThemePresetTest_persist");
    {
        Settings settings(dir / "settings.xml");
        ThemePresets::apply(settings, ThemePresets::builtinPresets()[0], std::nullopt);
        settings.setThemePresetFollowSystem(true);
        ThemePreset snap = ThemePresets::fromSettings(settings, "mine");
        EXPECT_EQ(snap.pageColor, Color(0xff2e3440U));
        EXPECT_EQ(snap.pageBorderColor, Color(0xff99c1f1U));
        EXPECT_EQ(snap.variant, THEME_VARIANT_FORCE_DARK);
        settings.transactionStart();
        settings.setThemePresetName("mine");
        settings.transactionEnd();
    }
    Settings loaded(dir / "settings.xml");
    loaded.load();
    EXPECT_EQ(loaded.getThemePresetName(), "mine");
    EXPECT_TRUE(loaded.isThemePresetFollowSystem());
    EXPECT_EQ(loaded.getBackgroundColor(), Color(0xff1b1b1eU));
    fs::remove_all(dir);
}
