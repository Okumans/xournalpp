/*
 * Xournal++
 *
 * The theme presets as cards with a preview, one of which is chosen
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>     // for size_t
#include <functional>  // for function
#include <string>
#include <vector>

#include <adwaita.h>

#include "gui/ThemePreview.h"
#include "util/raii/GObjectSPtr.h"

class ThemePresetGallery {
public:
    /**
     * @param flowBox Its selection is the chosen card.
     * @param chosen Called when the user chooses another card
     */
    ThemePresetGallery(GtkFlowBox* flowBox, std::function<void()> chosen);
    ~ThemePresetGallery();
    ThemePresetGallery(const ThemePresetGallery&) = delete;
    ThemePresetGallery& operator=(const ThemePresetGallery&) = delete;

    /// Replaces all cards, still without a preview, and chooses one
    void setCards(const std::vector<std::string>& names, size_t selected);
    void setPreview(size_t index, const xoj::theme::ThemePreview& preview);
    void select(size_t index);

    size_t getSelected() const;
    size_t size() const { return previews.size(); }

private:
    GtkWidget* createCard(const std::string& name);

    xoj::util::GObjectSPtr<GtkFlowBox> flowBox;
    std::function<void()> chosen;
    std::vector<GtkDrawingArea*> previews;
    size_t lastSelected = 0;
    bool updating = false;
};

/**
 * Shows the entries of the row, and of its list, with a preview.
 * @param previewAt The preview of the item at that position in the model (of strings)
 */
void showThemePreviews(AdwComboRow* row, const std::function<xoj::theme::ThemePreview(guint)>& previewAt);
