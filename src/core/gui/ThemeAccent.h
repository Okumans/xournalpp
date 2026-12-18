/*
 * Xournal++
 *
 * The system accent color, when the platform exposes one
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>

#include "util/Color.h"

namespace xoj::theme {
/// The system accent color. std::nullopt when libadwaita (< 1.6) or the platform does not provide one.
std::optional<Color> systemAccentColor();
}  // namespace xoj::theme
