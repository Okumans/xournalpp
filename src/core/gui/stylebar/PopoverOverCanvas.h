/*
 * Xournal++
 *
 * A popover beside which one goes on working on the canvas
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <gtk/gtk.h>

namespace xoj::stylebar {

/**
 * A popover which hides itself (GTK's autohide) takes the first click on the canvas for that. This one stays open and
 * leaves the click to the canvas. Everything else is as usual: it gets the keyboard when it opens, and Escape, a press
 * elsewhere in the window or another widget which gets the keyboard closes it.
 */
void keepOpenOverCanvas(GtkPopover* popover);

}  // namespace xoj::stylebar
