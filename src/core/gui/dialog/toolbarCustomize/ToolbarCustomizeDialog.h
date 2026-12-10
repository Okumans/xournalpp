/*
 * Xournal++
 *
 * Toolbar edit dialog
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>
#include <vector>

#include <gdk/gdk.h>      // for GdkContentProvider, GdkDrag
#include <glib-object.h>  // for GValue
#include <glib.h>         // for gboolean
#include <gtk/gtk.h>      // for GtkWidget, GtkDragSource, GtkDropTarget

#include "gui/toolbarMenubar/model/ColorPalette.h"
#include "util/raii/GtkWindowUPtr.h"

class AbstractToolItem;
struct Palette;
class MainWindow;
class ToolbarDragDropHandler;
class GladeSearchpath;

class ToolbarCustomizeDialog {
public:
    ToolbarCustomizeDialog(GladeSearchpath* gladeSearchPath, MainWindow* win, ToolbarDragDropHandler* handler);
    ~ToolbarCustomizeDialog();

public:
    inline GtkWindow* getWindow() const { return window.get(); }

    void show(GtkWindow* parent);

private:
    struct ToolItemDragData;
    struct ColorToolItemDragData;

    std::vector<ToolItemDragData> buildToolDataVector(const std::vector<std::unique_ptr<AbstractToolItem>>& tools);
    std::vector<ColorToolItemDragData> buildColorDataVector(const Palette& palette);

private:
    static auto dropReceivedCb(GtkDropTarget* target, const GValue* value, double x, double y,
                               ToolbarCustomizeDialog* dlg) -> gboolean;

    static auto toolitemDragPrepare(GtkDragSource* source, double x, double y, ToolItemDragData* data)
            -> GdkContentProvider*;
    static void toolitemDragBegin(GtkDragSource* source, GdkDrag* drag, ToolItemDragData* data);
    static void toolitemDragEnd(GtkDragSource* source, GdkDrag* drag, gboolean deleteData, ToolItemDragData* data);

    static auto toolitemColorDragPrepare(GtkDragSource* source, double x, double y, ColorToolItemDragData* data)
            -> GdkContentProvider*;
    static void toolitemColorDragBegin(GtkDragSource* source, GdkDrag* drag, ColorToolItemDragData* data);
    static void toolitemColorDragEnd(GtkDragSource* source, GdkDrag* drag, gboolean deleteData,
                                     ColorToolItemDragData* data);

private:
    /**
     * @brief Stores the widget and other data associated to each drag-able toolbar item
     * Modifications are not allowed to avoid vector reallocation and pointer invalidation
     * (pointers are fed to g_signal's callback data)
     */
    const std::vector<ToolItemDragData> itemData;
    /**
     * @brief Stores the widget and other data associated to each drag-able color item
     */
    const std::vector<ColorToolItemDragData> colorItemData;

    xoj::util::GtkWindowUPtr window;
    GtkNotebook* notebook;
    Palette palette;
};
