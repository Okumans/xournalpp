/*
 * Xournal++
 *
 * Icon sizes used in the toolbars.
 *
 * GtkToolbar (GTK3) rendered every tool item with GTK_ICON_SIZE_LARGE_TOOLBAR (24px) whatever size the application
 * requested. GTK4 has no such widget, so the size has to be requested explicitly on each toolbar icon.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <gtk/gtk.h>

#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr

namespace xoj::toolbar {
/// Equivalent of GTK_ICON_SIZE_LARGE_TOOLBAR from GTK3
constexpr int TOOLBAR_ICON_SIZE = 24;

/// Create an icon sized like the icons of a GTK3 GtkToolbar
/// @param iconName the name of an icon, or the absolute path of an image
inline GtkWidget* newToolbarIcon(const char* iconName) {
    GtkWidget* image = nullptr;
    if (g_path_is_absolute(iconName)) {
        xoj::util::GObjectSPtr<GFile> file(g_file_new_for_path(iconName), xoj::util::adopt);
        xoj::util::GObjectSPtr<GIcon> icon(g_file_icon_new(file.get()), xoj::util::adopt);
        image = gtk_image_new_from_gicon(icon.get());
    } else {
        image = gtk_image_new_from_icon_name(iconName);
    }
    gtk_image_set_pixel_size(GTK_IMAGE(image), TOOLBAR_ICON_SIZE);
    return image;
}

/// Replacement for gtk_button_set_icon_name() producing a toolbar-sized icon
inline void setToolbarButtonIcon(GtkButton* button, const char* iconName) {
    gtk_button_set_child(button, newToolbarIcon(iconName));
}
}  // namespace xoj::toolbar
