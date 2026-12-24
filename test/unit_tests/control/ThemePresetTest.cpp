#include <fstream>
#include <optional>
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
    EXPECT_EQ(presets[0].pageColor, Color(0xff333333U));
    EXPECT_EQ(presets[0].betweenPagesColor, Color(0xff1b1b1eU));
    EXPECT_EQ(presets[0].role(CanvasRole::PageBorder).color, Color(0xff99c1f1U));
    EXPECT_EQ(presets[0].role(CanvasRole::PageBorder).accent, (AccentRule{true, -20}));
    EXPECT_EQ(presets[1].role(CanvasRole::PageBorder).accent, (AccentRule{true, 0}));
    EXPECT_EQ(presets[1].name, "light");
    EXPECT_EQ(presets[1].pageColor, Colors::white);
    EXPECT_EQ(presets[1].role(CanvasRole::PageBorder).color, Color(0xff3584e4U));
}

TEST(ThemePresetTest, pageBorderUsesAccentOnlyWhenAvailable) {
    auto dark = ThemePresets::builtinPresets()[0];
    EXPECT_EQ(ThemePresets::resolveRole(dark, CanvasRole::PageBorder, std::nullopt), Color(0xff99c1f1U));
    // Dark: the accent 20% darker
    EXPECT_EQ(ThemePresets::resolveRole(dark, CanvasRole::PageBorder, Color(0xff6450c8U)), Color(0xff5040a0U));
    auto light = ThemePresets::builtinPresets()[1];
    EXPECT_EQ(ThemePresets::resolveRole(light, CanvasRole::PageBorder, Color(0xff112233U)), Color(0xff112233U));
    dark.role(CanvasRole::PageBorder).accent.use = false;
    EXPECT_EQ(ThemePresets::resolveRole(dark, CanvasRole::PageBorder, Color(0xff112233U)), Color(0xff99c1f1U));
}

TEST(ThemePresetTest, serializeParseRoundTrip) {
    ThemePreset p = ThemePresets::builtinPresets()[1];  // opaque colors for the roles not set below
    p.builtin = false;
    p.name = "Mé thème €";
    p.betweenPagesColor = Color(0xff010203U);
    p.pageColor = Color(0xff0a0b0cU);
    p.role(CanvasRole::PageBorder) = {Color(0xff102030U), {true, -35}};
    p.role(CanvasRole::Selection) = {Color(0xffaabbccU), {false, 12}};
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

TEST(ThemePresetTest, accentShadeIsClampedAndTolerant) {
    const std::string base = "xoj/themepreset\nname=S\npageBorderAccent=true\n";
    auto shadeOf = [&](const char* line) {
        return ThemePresets::parse(base + line)->role(CanvasRole::PageBorder).accent.shade;
    };
    EXPECT_EQ(shadeOf("pageBorderAccentShade=-250\n"), -100);
    EXPECT_EQ(shadeOf("pageBorderAccentShade=40\n"), 40);
    EXPECT_EQ(shadeOf("pageBorderAccentShade=dark\n"), 0);
}

TEST(ThemePresetTest, shadeMixesTowardBlackOrWhite) {
    EXPECT_EQ(Util::shade(Color(0xff6450c8U), -20), Color(0xff5040a0U));
    EXPECT_EQ(Util::shade(Color(0xff6450c8U), 0), Color(0xff6450c8U));
    EXPECT_EQ(Util::shade(Color(0xff000000U), 50), Color(0xff808080U));
    EXPECT_EQ(Util::shade(Color(0x80ffffffU), -100), Color(0x80000000U));  // alpha kept
    EXPECT_EQ(Util::shade(Color(0xff6450c8U), -500), Color(0xff000000U));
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
    EXPECT_EQ(settings.getCanvasColor(CanvasRole::PageBorder), Util::shade(accent, -20));
    EXPECT_EQ(settings.getCanvasColor(CanvasRole::Selection), Util::shade(accent, -20));
    EXPECT_EQ(settings.getColorPaletteSetting().filename(), "xournalpp-dark.gpl");
    EXPECT_EQ(settings.getThemeVariant(), THEME_VARIANT_FORCE_DARK);
    EXPECT_EQ(settings.getThemePresetName(), "dark");
    EXPECT_TRUE(ThemePresets::matches(ThemePresets::fromSettings(settings, ""), dark, accent));
    EXPECT_FALSE(
            ThemePresets::matches(ThemePresets::fromSettings(settings, ""), ThemePresets::builtinPresets()[1], accent));

    // Without accent: the fallback color; the variant can be left alone
    ThemePresets::apply(settings, ThemePresets::builtinPresets()[1], std::nullopt, false);
    EXPECT_EQ(settings.getCanvasColor(CanvasRole::PageBorder), Color(0xff3584e4U));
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
        EXPECT_EQ(snap.pageColor, Color(0xff333333U));
        EXPECT_EQ(snap.role(CanvasRole::PageBorder).color, Color(0xff99c1f1U));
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

TEST(ThemePresetTest, roundTripIsDrivenByTheFieldTable) {
    ThemePreset p;
    p.name = "table";
    uint32_t next = 0xff010101U;
    for (const auto& f: ThemePresets::COLOR_FIELDS) {
        f.value(p) = Color(next);
        next += 0x010203U;
        if (AccentRule* rule = f.accent(p)) {
            *rule = AccentRule{true, 15};
        }
    }
    p.palette = "xournalpp-dark.gpl";
    p.variant = THEME_VARIANT_FORCE_LIGHT;

    const std::string text = ThemePresets::serialize(p);
    for (const auto& f: ThemePresets::COLOR_FIELDS) {
        EXPECT_NE(text.find(f.key + "=#"), std::string::npos) << f.key;
        if (f.followsAccent()) {
            EXPECT_NE(text.find(f.accentKey + "=true"), std::string::npos) << f.accentKey;
            EXPECT_NE(text.find(f.accentShadeKey + "=15"), std::string::npos) << f.accentShadeKey;
        }
    }
    auto parsed = ThemePresets::parse(text);
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(*parsed, p);  // defaulted operator==: a new member cannot be forgotten

    for (auto v: {THEME_VARIANT_USE_SYSTEM, THEME_VARIANT_FORCE_DARK}) {
        p.variant = v;
        EXPECT_EQ(ThemePresets::parse(ThemePresets::serialize(p))->variant, v);
    }
}

TEST(ThemePresetTest, parseReadsFilesWrittenByEarlierVersions) {
    // Exactly what the first version of the preset feature wrote
    const std::string old =
            "xoj/themepreset\nname=Old one\nbetweenPages=#010203\npageColor=#0a0b0c\npageBorder=#102030\n"
            "pageBorderAccent=true\nselectionMarker=#aabbcc\npalette=builtin:xournalpp-dark.gpl\nvariant=keep\n";
    auto p = ThemePresets::parse(old);
    ASSERT_TRUE(p.has_value());
    EXPECT_EQ(p->name, "Old one");
    EXPECT_EQ(p->betweenPagesColor, Color(0xff010203U));
    EXPECT_EQ(p->pageColor, Color(0xff0a0b0cU));
    EXPECT_EQ(p->role(CanvasRole::PageBorder).color, Color(0xff102030U));
    EXPECT_EQ(p->role(CanvasRole::PageBorder).accent, (AccentRule{true, 0}));  // no shade key: the plain accent
    EXPECT_EQ(p->role(CanvasRole::Selection).color, Color(0xffaabbccU));
    // Roles the old file does not know: the Light colors, not following the accent
    const ThemePreset lightPreset = ThemePresets::builtinPresets()[1];
    for (CanvasRole r:
         {CanvasRole::SearchHit, CanvasRole::LinkHighlight, CanvasRole::TextSelection, CanvasRole::SelectionAction}) {
        EXPECT_EQ(p->role(r).color, lightPreset.role(r).color) << indexOf(r);
        EXPECT_EQ(p->role(r).accent, AccentRule{}) << indexOf(r);
    }
    EXPECT_EQ(p->palette, fs::path("xournalpp-dark.gpl"));
    EXPECT_EQ(p->variant, std::nullopt);

    EXPECT_EQ(ThemePresets::parse(old + "variant=forceDark\n")->variant, THEME_VARIANT_FORCE_DARK);

    // Missing keys come from the Light preset
    auto sparse = ThemePresets::parse("xoj/themepreset\nname=Sparse\npageColor=#123456\n");
    ASSERT_TRUE(sparse.has_value());
    const ThemePreset light = ThemePresets::builtinPresets()[1];
    EXPECT_EQ(sparse->pageColor, Color(0xff123456U));
    EXPECT_EQ(sparse->betweenPagesColor, light.betweenPagesColor);
    EXPECT_EQ(sparse->canvas.size(), light.canvas.size());
    EXPECT_EQ(sparse->role(CanvasRole::Selection).color, light.role(CanvasRole::Selection).color);
    EXPECT_EQ(sparse->palette, light.palette);
    EXPECT_FALSE(sparse->builtin);
}

TEST(ThemePresetTest, presetsAreLookedUpByName) {
    fs::path dir = tempDir("ThemePresetTest_lookup");
    ThemePreset mine = ThemePresets::builtinPresets()[0];
    mine.name = "Mine";
    mine.builtin = false;
    mine.pageColor = Color(0xff123456U);
    ASSERT_TRUE(ThemePresets::saveUserPreset(dir, mine));

    ASSERT_EQ(ThemePresets::allPresets(dir).size(), 3U);
    EXPECT_EQ(ThemePresets::findPreset("dark", dir)->builtin, true);
    EXPECT_EQ(ThemePresets::findPreset("Mine", dir), mine);
    EXPECT_FALSE(ThemePresets::findPreset("missing", dir).has_value());

    // Follow system: the name to apply comes from the settings, for any preset
    Settings settings(dir / "settings.xml");
    EXPECT_EQ(settings.getThemePresetForLightStyle(), "light");
    EXPECT_EQ(settings.getThemePresetForDarkStyle(), "dark");
    settings.setThemePresetForDarkStyle("Mine");
    auto wanted = ThemePresets::findPreset(settings.getThemePresetForDarkStyle(), dir);
    ASSERT_TRUE(wanted.has_value());
    ThemePresets::apply(settings, *wanted, std::nullopt, false);
    EXPECT_EQ(settings.getThemePresetName(), "Mine");
    EXPECT_EQ(settings.getThemeVariant(), THEME_VARIANT_USE_SYSTEM);  // following keeps the variant
    EXPECT_EQ(settings.getPageTemplateSettings().getBackgroundColor(), Color(0xff123456U));
    fs::remove_all(dir);
}

TEST(ThemePresetTest, accentIsReResolvedWithoutTouchingTheRest) {
    fs::path dir = tempDir("ThemePresetTest_accent");
    Settings settings(dir / "settings.xml");
    const auto dark = ThemePresets::builtinPresets()[0];
    ThemePresets::apply(settings, dark, Color(0xff0a0b0cU));
    EXPECT_TRUE(ThemePresets::usesAccent(dark));
    settings.setBackgroundColor(Color(0xff777777U));  // an unrelated value stays as it is
    ThemePresets::applyAccent(settings, dark, Color(0xff112233U));
    EXPECT_EQ(settings.getCanvasColor(CanvasRole::PageBorder), Util::shade(Color(0xff112233U), -20));
    EXPECT_EQ(settings.getBackgroundColor(), Color(0xff777777U));
    ThemePreset fixed = dark;
    for (auto& rc: fixed.canvas) {
        rc.accent.use = false;
    }
    EXPECT_FALSE(ThemePresets::usesAccent(fixed));
    fs::remove_all(dir);
}

TEST(CanvasColorsTest, roleTableIsConsistent) {
    for (size_t i = 0; i < CANVAS_ROLES.size(); i++) {
        const CanvasRoleSpec& spec = CANVAS_ROLES[i];
        EXPECT_EQ(indexOf(spec.role), i) << spec.key;  // rows are in enum order: specOf() is a plain lookup
        EXPECT_GT(spec.fillAlpha, 0.0) << spec.key;
        EXPECT_LE(spec.fillAlpha, 1.0) << spec.key;
        for (size_t j = i + 1; j < CANVAS_ROLES.size(); j++) {
            EXPECT_NE(spec.key, CANVAS_ROLES[j].key);
            EXPECT_NE(spec.settingsKey, CANVAS_ROLES[j].settingsKey);
        }
    }
    // The preset table has a row per role, with accent keys derived from the role key
    size_t rows = 0;
    for (const auto& f: ThemePresets::COLOR_FIELDS) {
        if (f.role) {
            rows++;
            EXPECT_EQ(f.key, specOf(*f.role).key);
            EXPECT_EQ(f.accentKey, f.key + "Accent");
            EXPECT_EQ(f.accentShadeKey, f.key + "AccentShade");
        }
    }
    EXPECT_EQ(rows, CANVAS_ROLE_COUNT);
}

TEST(CanvasColorsTest, resolverAppliesAccentAndShade) {
    const Color fixed(0xff102030U);
    const Color accent(0xff6450c8U);
    EXPECT_EQ(CanvasColors::resolve({fixed, {false, 0}}, accent), fixed);       // rule not asking for the accent
    EXPECT_EQ(CanvasColors::resolve({fixed, {true, 0}}, std::nullopt), fixed);  // no accent on this platform
    EXPECT_EQ(CanvasColors::resolve({fixed, {true, 0}}, accent), accent);       // the accent itself
    EXPECT_EQ(CanvasColors::resolve({fixed, {true, -20}}, accent), Color(0xff5040a0U));  // 20% darker
    EXPECT_EQ(CanvasColors::resolve({fixed, {true, 30}}, accent), Util::shade(accent, 30));
    EXPECT_NE(CanvasColors::resolve({fixed, {true, 30}}, accent), accent);
}

TEST(CanvasColorsTest, fillAlphaComesFromTheTable) {
    for (const CanvasRoleSpec& spec: CANVAS_ROLES) {
        EXPECT_EQ(CanvasColors::fillAlpha(spec.role), spec.fillAlpha) << spec.key;
    }
    EXPECT_EQ(CanvasColors::fillAlpha(CanvasRole::Selection), 0.3);
    EXPECT_EQ(CanvasColors::fillAlpha(CanvasRole::LinkHighlight), 0.14);
}

TEST(CanvasColorsTest, everyRoleFollowsTheAccentOrFallsBack) {
    const Color accent(0xff0a4080U);
    for (const ThemePreset& preset: ThemePresets::builtinPresets()) {
        const bool dark = preset.name == ThemePresets::DARK_ID;
        for (const CanvasRoleSpec& spec: CANVAS_ROLES) {
            const RoleColor& rc = preset.role(spec.role);
            const bool destructive = spec.role == CanvasRole::SelectionAction;
            const bool fixedByDesign = destructive || spec.role == CanvasRole::SearchHitActive;
            EXPECT_EQ(rc.accent.use, !fixedByDesign) << preset.name << " " << spec.key;
            if (rc.accent.use) {
                EXPECT_EQ(rc.accent.shade, dark ? -20 : 0) << preset.name << " " << spec.key;
            }
            // With an accent: its tone; without (libadwaita < 1.6, other platform): the fixed color
            EXPECT_EQ(ThemePresets::resolveRole(preset, spec.role, accent),
                      rc.accent.use ? Util::shade(accent, rc.accent.shade) : rc.color);
            EXPECT_EQ(ThemePresets::resolveRole(preset, spec.role, std::nullopt), rc.color);
        }
    }
    // SelectionAction (no longer drawn; kept for saved settings) uses libadwaita's destructive colors
    EXPECT_EQ(ThemePresets::builtinPresets()[0].role(CanvasRole::SelectionAction).color, Color(0xffe01b24U));
    EXPECT_EQ(ThemePresets::builtinPresets()[1].role(CanvasRole::SelectionAction).color, Color(0xffc01c28U));
}

TEST(CanvasColorsTest, settingsStoreEveryRole) {
    fs::path dir = tempDir("CanvasColorsTest_settings");
    {
        Settings settings(dir / "settings.xml");
        for (const CanvasRoleSpec& spec: CANVAS_ROLES) {
            EXPECT_EQ(settings.getCanvasColor(spec.role), spec.fallback) << spec.key;  // default = fallback
        }
        uint32_t next = 0xff010203U;
        for (const CanvasRoleSpec& spec: CANVAS_ROLES) {
            settings.setCanvasColor(spec.role, Color(next));
            next += 0x030201U;
        }
        settings.save();
    }
    Settings loaded(dir / "settings.xml");
    loaded.load();
    uint32_t next = 0xff010203U;
    for (const CanvasRoleSpec& spec: CANVAS_ROLES) {
        EXPECT_EQ(loaded.getCanvasColor(spec.role), Color(next)) << spec.key;
        next += 0x030201U;
    }
    fs::remove_all(dir);
}

TEST(CanvasColorsTest, applyAndAccentChangeUpdateEveryAccentRole) {
    fs::path dir = tempDir("CanvasColorsTest_apply");
    Settings settings(dir / "settings.xml");
    const auto dark = ThemePresets::builtinPresets()[0];
    ThemePresets::apply(settings, dark, std::nullopt);
    for (const CanvasRoleSpec& spec: CANVAS_ROLES) {
        EXPECT_EQ(settings.getCanvasColor(spec.role), dark.role(spec.role).color) << spec.key;
    }
    const Color accent(0xff336699U);
    ThemePresets::applyAccent(settings, dark, accent);
    for (const CanvasRoleSpec& spec: CANVAS_ROLES) {
        const RoleColor& rc = dark.role(spec.role);
        EXPECT_EQ(settings.getCanvasColor(spec.role), CanvasColors::resolve(rc, accent)) << spec.key;
    }
    EXPECT_TRUE(ThemePresets::matches(ThemePresets::fromSettings(settings, ""), dark, accent));
    fs::remove_all(dir);
}
