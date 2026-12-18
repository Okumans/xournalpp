#pragma once


#include <filesystem>
#include <optional>
#include <vector>

#include <gtk/gtk.h>

#include "gui/Builder.h"
#include "gui/GladeGui.h"
#include "gui/toolbarMenubar/model/ColorPalette.h"
class SettingsDialogPaletteTab {
public:
    SettingsDialogPaletteTab(GladeSearchpath* gladeSearchPath, const std::vector<fs::path>& paletteDirectories);
    void renderPaletteTab(const fs::path& currentlySetPalettePath);
    auto getSelectedPalette() const -> std::optional<fs::path>;
    /// Select the row of the given palette file (no-op if it is not listed). @return whether it was found
    bool selectPalette(const fs::path& palettePath);
    inline GtkListBox* getListBox() const { return paletteListBox; }
    /// The AdwPreferencesPage listing the palettes
    inline GtkWidget* getPanel() const { return panel; }

private:
    std::vector<fs::path> allPaletteFilePaths;
    GtkLabel* colorPaletteExplainLabel;
    GtkListBox* paletteListBox;
    Builder builder;
    GtkWidget* panel;

    bool selectPalette(const fs::path& palettePath, bool byFileName);
    void setAllPaletteFilePaths(const std::vector<fs::path>& paletteDirectories);
    void renderColorPaletteExplainLabel() const;

    static auto newErrorListBoxRow(const fs::path& palettePath, const std::string& error) -> GtkWidget*;
    static auto newPaletteColorIconsBox(const Palette& palette) -> GtkWidget*;
    static auto newPaletteListBoxRow(Palette& palette) -> GtkWidget*;
    static void renderNoPaletteFoundDisclaimer(GtkListBox* lb);
    static auto renderPaletteListBoxRow(GtkListBox* lb, const fs::path& p) -> GtkWidget*;
};
