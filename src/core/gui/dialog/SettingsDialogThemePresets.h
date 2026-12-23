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
#include "gui/ThemePreview.h"
#include "util/Color.h"
#include "util/raii/GObjectSPtr.h"

#include "ThemePresetGallery.h"
#include "filesystem.h"

class Settings;
class SettingsDialogPaletteTab;

class SettingsDialogThemePresets {
public:
    SettingsDialogThemePresets(Builder& builder, Settings* settings, SettingsDialogPaletteTab& paletteTab,
                               GtkWindow* window);
    ~SettingsDialogThemePresets();
    SettingsDialogThemePresets(const SettingsDialogThemePresets&) = delete;
    SettingsDialogThemePresets& operator=(const SettingsDialogThemePresets&) = delete;

    /// Fill the list and select the preset matching the settings. Call after the other widgets are loaded.
    void load();
    /// Write the values only the preset group knows about (page color, last preset, follow system) to the settings
    void save();

private:
    /// Calls callback(this) upon the signal, as long as this lives
    void connect(gpointer object, const char* signal, GCallback callback);
    /// False while the widgets change for another reason than the user
    bool listensToUser() const;
    /// Fills the lists and selects the preset that gives this look, preferably the one of that name
    void rebuildList(const std::string& selectName, const ThemePreset& look);
    /// Whether the preset, if chosen now, gives this look
    bool givesLook(const ThemePreset& preset, const ThemePreset& look) const;
    void onSelectionChanged();
    void applyToWidgets(const ThemePreset& preset);
    ThemePreset fromWidgets(const std::string& name) const;
    void rememberStyleChoices();
    bool followSystem() const;
    ThemeVariant chosenVariant() const;
    fs::path chosenPalette() const;
    bool isPageShadowShown() const;
    /// What the canvas would look like with the preset chosen and everything else as it is in the dialog
    xoj::theme::ThemePreview previewOf(ThemePreset preset) const;
    void refreshPreviews();
    void showStylePreviews();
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

    std::vector<ThemePreset> presets;  ///< built-in first, then user presets
    /// "Custom" (what the widgets of the dialog add up to), then the presets: index = position + 1
    ThemePresetGallery gallery;
    /// The preset last chosen in the list: provides the values that have no widget (e.g. the page color)
    std::optional<ThemePreset> pending;
    std::string lightStylePreset;  ///< Presets to apply when following the system (preset names)
    std::string darkStylePreset;
    std::optional<Color> accent;
    bool updating = false;
    std::vector<xoj::util::GObjectSPtr<GObject>> connected;  ///< What connect() was called with
};
