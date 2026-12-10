#include "ToolbarDragDropHelper.h"

#include <glib-object.h>

#include "gui/ToolitemDragDrop.h"

namespace ToolbarDragDropHelper {

auto createToolItemContentProvider(const ToolItemDragDropData* data) -> GdkContentProvider* {
    if (!data) {
        return nullptr;
    }
    GValue value = G_VALUE_INIT;
    g_value_init(&value, XOJ_TYPE_TOOL_ITEM_DRAG_DATA);
    g_value_set_boxed(&value, data);
    GdkContentProvider* provider = gdk_content_provider_new_for_value(&value);
    g_value_unset(&value);
    return provider;
}

void setDragSourceIconFromWidget(GtkDragSource* source, GtkWidget* widget) {
    if (!source || !widget) {
        return;
    }
    if (GTK_IS_IMAGE(widget) && gtk_image_get_storage_type(GTK_IMAGE(widget)) == GTK_IMAGE_PAINTABLE) {
        if (GdkPaintable* paintable = gtk_image_get_paintable(GTK_IMAGE(widget))) {
            gtk_drag_source_set_icon(source, paintable, 0, 0);
            return;
        }
    }
    GdkPaintable* paintable = gtk_widget_paintable_new(widget);
    gtk_drag_source_set_icon(source, paintable, 0, 0);
    g_object_unref(paintable);
}

}  // namespace ToolbarDragDropHelper
