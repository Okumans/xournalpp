/*
 * Xournal++
 *
 * GTK's own print dialog (GtkPrintUnixDialog) and the print job it feeds (GtkPrintJob), where GTK has them
 *
 * They are used instead of gtk_print_operation_run() because the latter hands the whole dialog to the
 * org.freedesktop.portal.Print portal when one is running (xdg-desktop-portal-gtk is a GTK3 dialog on most desktops).
 * With the in-process dialog the look is the GTK4/Libadwaita one everywhere. Platforms without GtkPrintUnixDialog keep
 * the GtkPrintOperation code path.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#if defined(__has_include)
#if __has_include(<gtk/gtkunixprint.h>)
#define XOJ_HAS_GTK_UNIX_PRINT 1
#include <gtk/gtkunixprint.h>
#endif
#endif
