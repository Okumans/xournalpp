/*
 * Xournal++
 *
 * Theme presets: a named bundle of the canvas look (colors, palette, light/dark variant)
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "control/settings/SettingsEnums.h"  // for ThemeVariant
#include "util/Color.h"

#include "filesystem.h"

class Settings;

struct ThemePreset {
    /// Identifier. For built-in presets: "dark" or "light" (translated by the UI). For user presets: the user's name.
    std::string name;
    bool builtin = false;

    /// Settings::backgroundColor
    Color betweenPagesColor;
    /// Background color of new pages (page template)
    Color pageColor;
    /// Settings::selectionBorderColor; used when the system accent is not wanted or not available
    Color pageBorderColor;
    /// Use the system accent color as page border when the platform exposes one
    bool pageBorderUsesAccent = false;
    /// Settings::selectionMarkerColor
    Color selectionMarkerColor;
    /// Palette file: a file name in the built-in palette directory, or an absolute path
    fs::path palette;
    /// Light/dark variant to force. std::nullopt: leave the current variant alone.
    std::optional<ThemeVariant> variant;

    bool operator==(const ThemePreset& o) const;
};

namespace ThemePresets {
constexpr const char* DARK_ID = "dark";
constexpr const char* LIGHT_ID = "light";

/// The built-in presets, in display order (Dark, Light)
std::vector<ThemePreset> builtinPresets();

/// Locale-independent text form (key=value lines, colors as #rrggbb)
std::string serialize(const ThemePreset& preset);
std::optional<ThemePreset> parse(std::string_view text);

/// Name -> file name (without directory); stable, unique per name, filesystem-safe
std::string fileNameFor(const std::string& name);

/// Reads every *.ini of the directory (invalid files are skipped), sorted by name
std::vector<ThemePreset> loadUserPresets(const fs::path& dir);
bool saveUserPreset(const fs::path& dir, const ThemePreset& preset);
bool deleteUserPreset(const fs::path& dir, const std::string& name);

/// Page border color of the preset given the system accent (if any)
Color resolvePageBorder(const ThemePreset& preset, std::optional<Color> accent);

/// The palette path (absolute) of the preset
fs::path resolvePalettePath(const ThemePreset& preset);

/**
 * Copy the values of the preset into the settings. Existing documents are not touched: the page color only
 * changes the template of new pages.
 * @param applyVariant false: do not change the theme variant (e.g. when following the system)
 */
void apply(Settings& settings, const ThemePreset& preset, std::optional<Color> accent, bool applyVariant = true);

/// Snapshot of the current settings as a (user) preset
ThemePreset fromSettings(Settings& settings, const std::string& name);

/// Whether the settings currently show the preset's look
bool matches(Settings& settings, const ThemePreset& preset, std::optional<Color> accent);

/// Palette path <-> text ("builtin:file.gpl" or an absolute path)
std::string paletteToString(const fs::path& path);
fs::path paletteFromString(const std::string& text);
}  // namespace ThemePresets
