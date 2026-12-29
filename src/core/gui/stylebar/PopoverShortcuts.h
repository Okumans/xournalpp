/*
 * Xournal++
 *
 * What a popover of the style bar lets through to the window
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <gtk/gtk.h>

namespace xoj::stylebar {

/**
 * A popover takes the keyboard, and the shortcuts of the window do not reach it. Undo and redo are what one wants right
 * after a change made in it, so the popover hands them on. Only keys which nothing inside has used get there: a text
 * field keeps its own Ctrl+Z, and Escape, Enter and the arrows stay with the popover.
 */
void passUndoAndRedo(GtkPopover* popover);

}  // namespace xoj::stylebar
