/*
 * Xournal++
 *
 * A short message above the canvas
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string

#include <adwaita.h>  // for AdwToast, AdwToastOverlay

namespace xoj::gui {

/**
 * Shows the text, which is plain text and not markup.
 * @return the toast, which the overlay owns, to give it a button for example. nullptr without an overlay
 */
AdwToast* showToast(AdwToastOverlay* overlay, const std::string& text, unsigned seconds);

/// As showToast(), for what has to be read to its end: with as many lines as it needs
AdwToast* showLongToast(AdwToastOverlay* overlay, const std::string& text, unsigned seconds);

/// The toast of showLongToast() for what takes toasts itself, such as a window of preferences. `room` is where it shows
AdwToast* newLongToast(GtkWidget* room, const std::string& text, unsigned seconds);

/// Another text for a toast of showLongToast() or newLongToast()
void setLongToastText(AdwToast* toast, GtkWidget* room, const std::string& text);

/// How long the refusal of a setting is shown
inline constexpr unsigned REFUSAL_SECONDS = 8;

}  // namespace xoj::gui
