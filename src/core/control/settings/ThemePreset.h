/*
 * Xournal++
 *
 * Theme presets: a named bundle of the canvas look (colors, palette, light/dark variant)
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "control/settings/CanvasColors.h"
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
    /// The canvas colors (page border, selection, ...): the fixed color and the accent rule of each CanvasRole
    std::array<RoleColor, CANVAS_ROLE_COUNT> canvas;
    /// Palette file: a file name in the built-in palette directory, or an absolute path
    fs::path palette;
    /// Light/dark variant to force. std::nullopt: leave the current variant alone.
    std::optional<ThemeVariant> variant;

    auto role(CanvasRole r) -> RoleColor& { return canvas[indexOf(r)]; }
    auto role(CanvasRole r) const -> const RoleColor& { return canvas[indexOf(r)]; }

    bool operator==(const ThemePreset&) const = default;
};

namespace ThemePresets {
/**
 * One color of a preset: betweenPages, pageColor and one row per CanvasRole (generated from CANVAS_ROLES, so a new
 * role needs no row here). File format, apply, fromSettings, matches and the settings dialog's widget sync all
 * iterate the table.
 */
struct ColorField {
    std::string key;                 ///< Key in the preset file
    std::optional<CanvasRole> role;  ///< nullopt: betweenPages or pageColor
    Color ThemePreset::* member;     ///< The color when there is no role
    /// Color button of the settings dialog; nullptr: no widget (the value is carried along unchanged)
    const char* widgetId;
    std::string accentKey;       ///< key=true|false: AccentRule::use (empty: the color never follows the accent)
    std::string accentShadeKey;  ///< key=<percent>: AccentRule::shade

    bool followsAccent() const { return !accentKey.empty(); }
    Color& value(ThemePreset& preset) const;
    const Color& value(const ThemePreset& preset) const;
    /// nullptr when the color never follows the accent
    AccentRule* accent(ThemePreset& preset) const;
    const AccentRule* accent(const ThemePreset& preset) const;
    Color get(Settings& settings) const;
    void set(Settings& settings, Color color) const;
};

extern const std::vector<ColorField> COLOR_FIELDS;
}  // namespace ThemePresets

namespace ThemePresets {
constexpr const char* DARK_ID = "dark";
constexpr const char* LIGHT_ID = "light";

/// The built-in presets, in display order (Dark, Light)
std::vector<ThemePreset> builtinPresets();

/// Locale-independent text form (key=value lines, colors as #rrggbb)
std::string serialize(const ThemePreset& preset);
std::optional<ThemePreset> parse(std::string_view text);

/// Directory of the user presets (~/.config/xournalpp/themes)
fs::path userPresetDir();

/// Built-in presets, then the user presets of the directory (see loadUserPresets)
std::vector<ThemePreset> allPresets(const fs::path& dir = userPresetDir());

/// The preset of that name (built-in or user preset)
std::optional<ThemePreset> findPreset(const std::string& name, const fs::path& dir = userPresetDir());

/// Name -> file name (without directory); stable, unique per name, filesystem-safe
std::string fileNameFor(const std::string& name);

/// Reads every *.ini of the directory (invalid files are skipped), sorted by name
std::vector<ThemePreset> loadUserPresets(const fs::path& dir);
bool saveUserPreset(const fs::path& dir, const ThemePreset& preset);
bool deleteUserPreset(const fs::path& dir, const std::string& name);

/// Value of the color field given the system accent (if any)
Color resolveColor(const ColorField& field, const ThemePreset& preset, std::optional<Color> accent);

/// Color of the canvas role in the preset given the system accent (if any)
Color resolveRole(const ThemePreset& preset, CanvasRole role, std::optional<Color> accent);

/// The palette path (absolute) of the preset
fs::path resolvePalettePath(const ThemePreset& preset);

/**
 * Copy the values of the preset into the settings. Existing documents are not touched: the page color only
 * changes the template of new pages.
 * @param applyVariant false: do not change the theme variant (e.g. when following the system)
 */
void apply(Settings& settings, const ThemePreset& preset, std::optional<Color> accent, bool applyVariant = true);

/// Re-resolve the colors following the system accent only (the system accent changed since the preset was applied)
void applyAccent(Settings& settings, const ThemePreset& preset, std::optional<Color> accent);

/// Whether any color of the preset follows the system accent
bool usesAccent(const ThemePreset& preset);

/// Snapshot of the current settings as a (user) preset
ThemePreset fromSettings(Settings& settings, const std::string& name);

/// Whether the settings currently show the preset's look
bool matches(Settings& settings, const ThemePreset& preset, std::optional<Color> accent);

/// Palette path <-> text ("builtin:file.gpl" or an absolute path)
std::string paletteToString(const fs::path& path);
fs::path paletteFromString(const std::string& text);
}  // namespace ThemePresets
