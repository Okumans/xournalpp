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

#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr

namespace xoj::gui {

/// A message which is on screen, or may still get there. It can be kept: the toast stays valid, shown or not
class Toast {
public:
    Toast() = default;  ///< None
    explicit Toast(AdwToast* toast): toast(toast, xoj::util::ref) {}

    /// For a button, a signal or the window which is to show it. Null if there is none
    AdwToast* get() const { return toast.get(); }
    explicit operator bool() const { return static_cast<bool>(toast); }

    /// Another text, short or long, shown as the first one was. There must be a toast
    void setText(const std::string& text) const;

private:
    xoj::util::GObjectSPtr<AdwToast> toast;
};

/**
 * Shows the text, which is plain text and not markup.
 * @return the toast, to give it a button for example. None without an overlay
 */
Toast showToast(AdwToastOverlay* overlay, const std::string& text, unsigned seconds);

/// As showToast(), for what has to be read to its end: with as many lines as it needs
Toast showLongToast(AdwToastOverlay* overlay, const std::string& text, unsigned seconds);

/// The toast of showLongToast() for what takes toasts itself, such as a window of preferences, which has to be given
/// it. `room` is where it shows
[[nodiscard]] Toast newLongToast(GtkWidget* room, const std::string& text, unsigned seconds);

/// How long the refusal of a setting is shown
inline constexpr unsigned REFUSAL_SECONDS = 8;

}  // namespace xoj::gui
