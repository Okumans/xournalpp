/*
 * Xournal++
 *
 * Toolbar drag and drop helpers
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <gdk/gdk.h>  // for GdkContentProvider
#include <gtk/gtk.h>  // for GtkDragSource, GtkWidget

struct ToolItemDragDropData;

namespace ToolbarDragDropHelper {
GdkContentProvider* createToolItemContentProvider(const ToolItemDragDropData* data);
void setDragSourceIconFromWidget(GtkDragSource* source, GtkWidget* widget);
};  // namespace ToolbarDragDropHelper
