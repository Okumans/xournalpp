/*
 * Xournal++
 *
 * The "Theme preset" group of the settings dialog
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>
#include <string>
#include <vector>

#include <gtk/gtk.h>

#include "control/settings/ThemePreset.h"
#include "gui/Builder.h"
#include "util/Color.h"

class Settings;
class SettingsDialogPaletteTab;

class SettingsDialogThemePresets {
public:
    SettingsDialogThemePresets(Builder& builder, Settings* settings, SettingsDialogPaletteTab& paletteTab,
                               GtkWindow* window);

    /// Fill the list and select the preset matching the settings. Call after the other widgets are loaded.
    void load();
    /// Write the values only the preset group knows about (page color, last preset, follow system) to the settings
    void save();

private:
    void rebuildList(const std::string& selectName);
    void onSelectionChanged();
    void applyToWidgets(const ThemePreset& preset);
    ThemePreset fromWidgets(const std::string& name) const;
    void rememberStyleChoices();
    bool followSystem() const;
    void selectCustom();
    void updateButtons();
    void promptName(const std::string& title, const std::string& initial, ThemePreset base);
    void storeUserPreset(ThemePreset preset);
    const ThemePreset* selectedPreset() const;
    static std::string displayName(const ThemePreset& preset);

    Builder& builder;
    Settings* settings;
    SettingsDialogPaletteTab& paletteTab;
    GtkWindow* window;

    std::vector<ThemePreset> presets;  ///< built-in first, then user presets; combo index = position + 1
    /// The preset last chosen in the list: provides the values that have no widget (e.g. the page color)
    std::optional<ThemePreset> pending;
    std::string lightStylePreset;  ///< Presets to apply when following the system (preset names)
    std::string darkStylePreset;
    std::optional<Color> accent;
    bool updating = false;
};
