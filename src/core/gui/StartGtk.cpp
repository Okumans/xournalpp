#include "StartGtk.h"

#include <glib.h>
#include <gtk/gtk.h>

void xoj::gui::initGtkWithoutDesktopTheme() {
#ifdef __linux__
    if (g_getenv("GTK_THEME")) {
        return;  // The user wants a certain theme
    }
    // There are no threads yet, so the environment may change. The new variable is its last entry: taking it out
    // below moves no other entry, so the threads which GTK has started by then can read the environment meanwhile.
    g_setenv("GTK_THEME", "Adwaita-empty", false);
    gtk_init();
    gtk_settings_get_default();
    // It must be gone before adw_init(): with it, libadwaita would not load its own style
    g_unsetenv("GTK_THEME");
#endif
}
