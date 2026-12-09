/*
 * Xournal++
 *
 * Dialog for selecting a background color
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>     // for array
#include <functional>

#include <gdk/gdk.h>  // for GdkRGBA
#include <gtk/gtk.h>  // for GtkWindow, GtkColorDialog

#include "util/Color.h"
#include "util/raii/GObjectSPtr.h"

class Control;

/**
 * Count of last background colors
 */
const int LAST_BACKGROUND_COLOR_COUNT = 9;


class SelectBackgroundColorDialog {
public:
    SelectBackgroundColorDialog(Control* control, std::function<void(Color)> callback);

    /// Launches the GtkColorDialog asynchronously and deletes `this` when finished.
    void show(GtkWindow* parent);

private:
    void storeLastUsedValuesInSettings(GdkRGBA color);

private:
    Control* control{nullptr};

    /**
     * Last used background colors (stored in settings)
     */
    std::array<GdkRGBA, LAST_BACKGROUND_COLOR_COUNT> lastBackgroundColors{};

    xoj::util::GObjectSPtr<GtkColorDialog> dialog;
    std::function<void(Color)> callback;
};
