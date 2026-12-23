/*
 * Xournal++
 *
 * settings.xml must survive: a file that cannot be read, strings that are not UTF-8, symbolic links
 *
 * @license GNU GPLv2 or later
 */

#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <system_error>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/PrintHandler.h"
#include "control/settings/ButtonConfig.h"
#include "control/settings/Settings.h"
#include "model/Font.h"
#include "util/StringUtils.h"
#include "util/raii/GObjectSPtr.h"

#include "SaveTestUtils.h"
#include "filesystem.h"

using xoj::test::TempDir;

namespace {

std::string readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void writeFile(const fs::path& path, const std::string& content) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << content;
}

/// The files kept next to settings.xml because it could not be read
std::vector<fs::path> brokenCopies(const fs::path& dir) {
    std::vector<fs::path> res;
    for (const auto& entry: fs::directory_iterator(dir)) {
        if (entry.path().filename().string().starts_with("settings.xml.broken-")) {
            res.push_back(entry.path());
        }
    }
    return res;
}

const std::vector<std::string> UNREADABLE = {"", "<?xml version=\"1.0\"?>\n<settings><property name=\"displayDpi\" va",
                                             "<?xml version=\"1.0\"?><other/>", "not XML at all"};
}  // namespace

TEST(SettingsSafety, anUnreadableFileIsKeptAside) {
    for (const std::string& content: UNREADABLE) {
        SCOPED_TRACE(content);
        TempDir dir("xopp_settings_broken");
        const fs::path file = dir.path / "settings.xml";
        writeFile(file, content);

        Settings settings(file);
        EXPECT_FALSE(settings.load());
        settings.save();  // as the program does while starting

        const auto copies = brokenCopies(dir.path);
        ASSERT_EQ(copies.size(), 1U);
        EXPECT_EQ(readFile(copies[0]), content);
    }
}

TEST(SettingsSafety, earlierCopiesAreNeverOverwrittenAndTheirNumberIsBounded) {
    TempDir dir("xopp_settings_broken_again");
    const fs::path file = dir.path / "settings.xml";

    auto loadUnreadable = [&](const std::string& content) {
        writeFile(file, content);
        Settings settings(file);
        EXPECT_FALSE(settings.load());
    };
    loadUnreadable("first");
    loadUnreadable("first");  // the same file again, e.g. because it could not be replaced
    ASSERT_EQ(brokenCopies(dir.path).size(), 1U);
    const fs::path first = brokenCopies(dir.path)[0];

    loadUnreadable("second");
    ASSERT_EQ(brokenCopies(dir.path).size(), 2U);
    EXPECT_EQ(readFile(first), "first");

    for (int i = 0; i < 20; ++i) {
        loadUnreadable("number " + std::to_string(i));
    }
    const auto copies = brokenCopies(dir.path);
    EXPECT_EQ(copies.size(), 10U);
    EXPECT_TRUE(
            std::any_of(copies.begin(), copies.end(), [](const fs::path& p) { return readFile(p) == "number 19"; }));
}

TEST(SettingsSafety, aReadableFileIsNotCopied) {
    TempDir dir("xopp_settings_fine");
    const fs::path file = dir.path / "settings.xml";
    Settings(file).save();
    Settings settings(file);
    EXPECT_TRUE(settings.load());
    EXPECT_TRUE(brokenCopies(dir.path).empty());
}

#ifndef _WIN32
TEST(SettingsSafety, aFileThatCannotBeCopiedIsNotOverwritten) {
    if (geteuid() == 0) {
        GTEST_SKIP() << "root can read every file";
    }
    TempDir dir("xopp_settings_unreadable");
    const fs::path file = dir.path / "settings.xml";
    writeFile(file, "secret");
    fs::permissions(file, fs::perms::none);

    Settings settings(file);
    EXPECT_FALSE(settings.load());
    settings.save();

    fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write);
    EXPECT_EQ(readFile(file), "secret");
}
#endif

namespace {
struct StringProperty {
    const char* name;
    bool isPath;
    std::function<void(Settings&, const std::string&)> set;
    std::function<std::string(Settings&)> get;
};

std::string bytes(const fs::path& p) { return std::string(char_cast(p.u8string())); }
fs::path pathOf(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::u8string u8(const std::string& s) { return std::u8string(s.begin(), s.end()); }

#define PATH_PROPERTY(label, setter, getter)                                      \
    {label, true, [](Settings& s, const std::string& v) { s.setter(pathOf(v)); }, \
     [](Settings& s) { return bytes(s.getter()); }}
#define STRING_PROPERTY(label, setter, getter)                             \
    {label, false, [](Settings& s, const std::string& v) { s.setter(v); }, \
     [](Settings& s) { return std::string(s.getter()); }}
#define MEMBER_PROPERTY(label, member)       \
    {label, false,                           \
     [](Settings& s, const std::string& v) { \
         s.member = v;                       \
         s.save();                           \
     },                                      \
     [](Settings& s) { return std::string(s.member); }}

/// Every string and path that Settings stores
const std::vector<StringProperty> PROPERTIES = {
        PATH_PROPERTY("lastSavePath", setLastSavePath, getLastSavePath),
        PATH_PROPERTY("lastOpenPath", setLastOpenPath, getLastOpenPath),
        PATH_PROPERTY("lastImagePath", setLastImagePath, getLastImagePath),
        PATH_PROPERTY("colorPalette", setColorPaletteSetting, getColorPaletteSetting),
#ifdef ENABLE_AUDIO
        PATH_PROPERTY("audioFolder", setAudioFolder, getAudioFolder),
#endif
        {"latexSettings.globalTemplatePath", true,
         [](Settings& s, const std::string& v) {
             s.latexSettings.globalTemplatePath = pathOf(v);
             s.save();
         },
         [](Settings& s) { return bytes(s.latexSettings.globalTemplatePath); }},
        STRING_PROPERTY("selectedToolbar", setSelectedToolbar, getSelectedToolbar),
        STRING_PROPERTY("themePresetName", setThemePresetName, getThemePresetName),
        STRING_PROPERTY("themePresetForLightStyle", setThemePresetForLightStyle, getThemePresetForLightStyle),
        STRING_PROPERTY("themePresetForDarkStyle", setThemePresetForDarkStyle, getThemePresetForDarkStyle),
        STRING_PROPERTY("pluginEnabled", setPluginEnabled, getPluginEnabled),
        STRING_PROPERTY("pluginDisabled", setPluginDisabled, getPluginDisabled),
        STRING_PROPERTY("sizeUnit", setSizeUnit, getSizeUnit),
        STRING_PROPERTY("preferredLocale", setPreferredLocale, getPreferredLocale),
        {"defaultSaveName", false, [](Settings& s, const std::string& v) { s.setDefaultSaveName(u8(v)); },
         [](Settings& s) { return std::string(char_cast(s.getDefaultSaveName())); }},
        {"defaultPdfExportName", false, [](Settings& s, const std::string& v) { s.setDefaultPdfExportName(u8(v)); },
         [](Settings& s) { return std::string(char_cast(s.getDefaultPdfExportName())); }},
        MEMBER_PROPERTY("latexSettings.defaultText", latexSettings.defaultText),
        MEMBER_PROPERTY("latexSettings.genCmd", latexSettings.genCmd),
        MEMBER_PROPERTY("latexSettings.sourceViewThemeId", latexSettings.sourceViewThemeId),
        MEMBER_PROPERTY("latexSettings.externalEditorCmd", latexSettings.externalEditorCmd),
        MEMBER_PROPERTY("latexSettings.temporaryFileExt", latexSettings.temporaryFileExt),
        {"font", false,
         [](Settings& s, const std::string& v) {
             XojFont f;
             f.setName(v);
             f.setSize(12);
             s.setFont(f);
         },
         [](Settings& s) { return s.getFont().getName(); }},
        {"latexSettings.editorFont", false,
         [](Settings& s, const std::string& v) {
             s.latexSettings.editorFont.setName(v);
             s.save();
         },
         [](Settings& s) { return s.latexSettings.editorFont.getName(); }},
        {"value in a data element", false,
         [](Settings& s, const std::string& v) {
             s.getCustomElement("test").setString("key", v);
             s.save();
         },
         [](Settings& s) {
             std::string v;
             s.getCustomElement("test").getString("key", v);
             return v;
         }},
        {"name of a data attribute", false,
         [](Settings& s, const std::string& v) {
             s.getCustomElement("test").setString(v, "x");
             s.save();
         },
         [](Settings& s) {
             auto& attributes = s.getCustomElement("test").attributes();
             return attributes.empty() ? std::string() : attributes.begin()->first;
         }},
        {"name of a data element", false,
         [](Settings& s, const std::string& v) {
             s.getCustomElement("test").child(v).setString("key", "x");
             s.save();
         },
         [](Settings& s) {
             auto& children = s.getCustomElement("test").children();
             return children.empty() ? std::string() : children.begin()->first;
         }},
};
}  // namespace

TEST(SettingsSafety, everyStringAndPathLeavesAReadableFile) {
    const std::vector<std::string> values = {"/tmp/plain name", "/tmp/\xc3\xa9t\xc3\xa9 \xe2\x82\xac & <\"'>",
                                             "/tmp/latin-1 \xe9t\xe9/100%", "/tmp/control \x01 char",
                                             "xoj-escaped-path:%2Fliteral"};
#ifdef _WIN32
    const auto isPossiblePath = [](const std::string& v) {
        return static_cast<bool>(g_utf8_validate(v.data(), static_cast<gssize>(v.size()), nullptr));
    };
#else
    const auto isPossiblePath = [](const std::string&) { return true; };
#endif
    const std::string language = g_getenv("LANGUAGE") ? g_getenv("LANGUAGE") : "";

    for (const StringProperty& property: PROPERTIES) {
        for (const std::string& value: values) {
            if (property.isPath && !isPossiblePath(value)) {
                continue;
            }
            SCOPED_TRACE(std::string(property.name) + " = " + value);
            TempDir dir("xopp_settings_strings");
            const fs::path file = dir.path / "settings.xml";

            Settings settings(file);
            const std::string fallback = property.get(settings);
            settings.setDisplayDpi(123);
            property.set(settings, value);
            settings.save();

            Settings loaded(file);
            ASSERT_TRUE(loaded.load()) << "all settings are lost";
            EXPECT_EQ(loaded.getDisplayDpi(), 123);

            const bool storable = g_utf8_validate(value.data(), static_cast<gssize>(value.size()), nullptr) &&
                                  value.find('\x01') == std::string::npos;
            EXPECT_EQ(property.get(loaded), storable || property.isPath ? value : fallback);
        }
    }
    g_setenv("LANGUAGE", language.c_str(), true);
}

/// The settings may come from another system
TEST(SettingsSafety, aStoredPathThatIsNotUtf8CanBeReadEverywhere) {
    TempDir dir("xopp_settings_foreign_path");
    const fs::path file = dir.path / "settings.xml";
    writeFile(file, "<?xml version=\"1.0\"?>\n<settings>"
                    "<property name=\"lastSavePath\" value=\"xoj-escaped-path:/tmp/latin-1%E9\"/>"
                    "<property name=\"displayDpi\" value=\"123\"/></settings>");
    Settings settings(file);
    ASSERT_TRUE(settings.load());
    EXPECT_EQ(settings.getDisplayDpi(), 123);
#ifdef _WIN32
    EXPECT_TRUE(settings.getLastSavePath().empty());
#else
    EXPECT_EQ(bytes(settings.getLastSavePath()), "/tmp/latin-1\xe9");
#endif
}

TEST(SettingsSafety, aDeviceNameThatIsNotUtf8LeavesAReadableFile) {
    TempDir dir("xopp_settings_device");
    const fs::path file = dir.path / "settings.xml";
    Settings settings(file);
    settings.setDisplayDpi(123);
    settings.setDeviceClassForDevice("Tablet \xe9", GDK_SOURCE_PEN, InputDeviceTypeOption::Pen);
    settings.getButtonConfig(BUTTON_TOUCH)->device = "Touch \xe9";
    settings.save();

    Settings loaded(file);
    ASSERT_TRUE(loaded.load());
    EXPECT_EQ(loaded.getDisplayDpi(), 123);
}

#ifndef _WIN32  // MinGW's file system library cannot make symbolic links
TEST(SettingsSafety, aSymbolicLinkStaysOne) {
    TempDir dir("xopp_settings_link");
    const fs::path real = dir.path / "dotfiles" / "settings.xml";
    const fs::path link = dir.path / "settings.xml";
    fs::create_directories(real.parent_path());
    Settings(real).save();
    fs::create_symlink(fs::path("dotfiles") / "settings.xml", link);

    Settings settings(link);
    ASSERT_TRUE(settings.load());
    settings.setDisplayDpi(123);
    settings.save();

    EXPECT_TRUE(fs::is_symlink(link));
    EXPECT_NE(readFile(real).find("name=\"displayDpi\" value=\"123\""), std::string::npos);
}

TEST(SettingsSafety, aSymbolicLinkToThePrintSettingsStaysOne) {
    TempDir dir("xopp_print_settings_link");
    const fs::path real = dir.path / "real.ini";
    const fs::path link = dir.path / "print-config.ini";
    writeFile(real, "");
    fs::create_symlink(real, link);

    xoj::util::GObjectSPtr<GtkPrintSettings> settings(gtk_print_settings_new(), xoj::util::adopt);
    gtk_print_settings_set(settings.get(), "xopp-test-key", "value");
    ASSERT_TRUE(PrintHandler::savePrintSettingsAtomically(settings.get(), link));

    EXPECT_TRUE(fs::is_symlink(link));
    EXPECT_NE(readFile(real).find("xopp-test-key"), std::string::npos);
}
#endif
