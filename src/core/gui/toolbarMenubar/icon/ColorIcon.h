/*
 * Xournal++
 *
 * Icon for color buttons
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>

#include <gtk/gtk.h>  // for GtkWidget

#include "util/Color.h"  // for Color

namespace ColorIcon {
/// What the icon shows.
enum class Style {
    /// A filled dot: one ink of the palette. A secondary color (the recolored ink) shows as a quarter in a corner.
    SWATCH,
    /// The custom color button: the current color as a dot inside a thin hue ring ("any color").
    PICKER,
};

/**
 * A `size` x `size` widget drawing the color as vector shapes, so it stays crisp at any display scale.
 * The edge is derived from the widget's foreground color and therefore follows light and dark mode.
 */
GtkWidget* newGtkImage(Color color, int size = 22, Style style = Style::SWATCH,
                       std::optional<Color> secondaryColor = std::nullopt);
};  // namespace ColorIcon
