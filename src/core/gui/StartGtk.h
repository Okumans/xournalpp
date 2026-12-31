/*
 * Xournal++
 *
 * The start of GTK
 *
 * @license GNU GPLv2 or later
 */

#pragma once

namespace xoj::gui {

/**
 * Initialises GTK without the theme of the desktop. GTK reads that theme when its settings are made, and libadwaita
 * puts its own in its place a moment later, so it is read for nothing. Call it before anything else makes the settings
 * (adw_init() does). Without a display it ends the program with GTK's message, as gtk_init() does.
 *
 * Does nothing outside of Linux, and if the user set GTK_THEME: GTK is then initialised later, as usual.
 */
void initGtkWithoutDesktopTheme();

}  // namespace xoj::gui
