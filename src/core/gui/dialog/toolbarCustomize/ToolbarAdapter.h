/*
 * Xournal++
 *
 * Toolbar drag & drop helper class
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string

#include <gdk/gdk.h>      // for GdkDrag, GdkDragAction, GdkContentProvider
#include <glib-object.h>  // for GValue
#include <glib.h>         // for gboolean
#include <gtk/gtk.h>      // for GtkWidget, GtkDragSource, GtkDropTarget

#include "gui/toolbarMenubar/model/ColorPalette.h"

class AbstractToolItem;
class MainWindow;
class ToolMenuHandler;

class ToolbarAdapter {
public:
    ToolbarAdapter(GtkWidget* toolbar, std::string toolbarName, ToolMenuHandler* toolHandler, MainWindow* window);
    ~ToolbarAdapter();

private:
    void cleanupToolbars();
    void prepareToolItems();
    void cleanToolItem(GtkWidget* it);
    void prepareToolItem(GtkWidget* it);
    void showToolbar();

    void clearDropHighlight();
    void updateDropHighlight(int pos);
    void insertWidgetAt(GtkWidget* child, int pos);
    auto toolbarGetDropIndex(double x, double y) const -> int;

private:
    /**
     * Drag a Toolitem from toolbar
     */
    static auto toolitemDragPrepare(GtkDragSource* source, double x, double y, ToolbarAdapter* adapter)
            -> GdkContentProvider*;
    static void toolitemDragBegin(GtkDragSource* source, GdkDrag* drag, ToolbarAdapter* adapter);
    static void toolitemDragEnd(GtkDragSource* source, GdkDrag* drag, gboolean deleteData, ToolbarAdapter* adapter);

    /**
     * Remove a toolbar item from the tool where it was
     */
    void removeFromToolbar(AbstractToolItem* item, const std::string& toolbarName, int id);

    /**
     * A tool item was dragged over or dropped on the toolbar
     */
    static auto toolbarDragMotionCb(GtkDropTarget* target, double x, double y, ToolbarAdapter* adapter)
            -> GdkDragAction;
    static void toolbarDragLeaveCb(GtkDropTarget* target, ToolbarAdapter* adapter);
    static auto toolbarDropCb(GtkDropTarget* target, const GValue* value, double x, double y, ToolbarAdapter* adapter)
            -> gboolean;

private:
    GtkWidget* w = nullptr;
    GtkDropTarget* dropTarget = nullptr;
    GtkWidget* dropHighlight = nullptr;
    std::string toolbarName;
    MainWindow* window = nullptr;

    Palette palette;
};
