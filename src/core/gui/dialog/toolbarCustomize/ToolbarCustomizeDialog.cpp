#include "ToolbarCustomizeDialog.h"

#include <cstddef>  // for size_t
#include <string>   // for string
#include <vector>   // for vector

#include <glib-object.h>  // for G_CALLBACK

#include "control/Control.h"  // for Control
#include "gui/Builder.h"
#include "gui/MainWindow.h"                         // for MainWindow
#include "gui/ToolitemDragDrop.h"                   // for ToolItemDragDropData
#include "gui/toolbarMenubar/AbstractToolItem.h"    // for AbstractToolItem
#include "gui/toolbarMenubar/ToolMenuHandler.h"     // for ToolMenuHandler
#include "gui/toolbarMenubar/icon/ColorIcon.h"      // for ColorIcon
#include "gui/toolbarMenubar/model/ColorPalette.h"  // for Palette
#include "util/Assert.h"                            // for xoj_assert
#include "util/Color.h"                             // for Color
#include "util/EnumIndexedArray.h"
#include "util/NamedColor.h"  // for NamedColor
#include "util/i18n.h"        // for _, C_
#include "util/raii/GObjectSPtr.h"

#include "ToolItemDragCurrentData.h"  // for ToolItemDragCurrentData
#include "ToolbarDragDropHandler.h"   // for ToolbarDragDropHandler
#include "ToolbarDragDropHelper.h"    // for createToolItemContentProvider

class GladeSearchpath;

/*
 * struct used for data necessary for dragging
 * during toolbar customization
 */
struct ToolbarCustomizeDialog::ToolItemDragData {
    ToolbarCustomizeDialog* dlg;
    GtkWidget* icon;
    AbstractToolItem* item;
    xoj::util::WidgetSPtr box;
};

struct ToolbarCustomizeDialog::ColorToolItemDragData {
    ToolbarCustomizeDialog* dlg;
    size_t paletteColorIndex;
    xoj::util::WidgetSPtr box;
};

constexpr auto UI_FILE = "toolbarCustomizeDialog.ui";
constexpr auto UI_DIALOG_NAME = "DialogCustomizeToolbar";

ToolbarCustomizeDialog::ToolbarCustomizeDialog(GladeSearchpath* gladeSearchPath, MainWindow* win,
                                               ToolbarDragDropHandler* handler):
        itemData(buildToolDataVector(win->getToolMenuHandler()->getToolItems())),
        colorItemData(buildColorDataVector(handler->getControl()->getPalette())),
        palette(handler->getControl()->getPalette()) {
    Builder builder(gladeSearchPath, UI_FILE);
    window.reset(GTK_WINDOW(builder.get(UI_DIALOG_NAME)));
    notebook = GTK_NOTEBOOK(builder.get("notebook"));

    using Cat = AbstractToolItem::Category;
    EnumIndexedArray<std::string, Cat> labels;
    labels[Cat::AUDIO] = C_("Item category in toolbar customization dialog", "Audio");
    labels[Cat::COLORS] = C_("Item category in toolbar customization dialog", "Colors");
    labels[Cat::FILES] = C_("Item category in toolbar customization dialog", "Files");
    labels[Cat::MISC] = C_("Item category in toolbar customization dialog", "Miscellaneous");
    labels[Cat::NAVIGATION] = C_("Item category in toolbar customization dialog", "Navigation");
    labels[Cat::SELECTION] = C_("Item category in toolbar customization dialog", "Selection");
    labels[Cat::TOOLS] = C_("Item category in toolbar customization dialog", "Tools");
    labels[Cat::SEPARATORS] = C_("Item category in toolbar customization dialog", "Separators");
    labels[Cat::PLUGINS] = C_("Item category in toolbar customization dialog", "Plugins");
    EnumIndexedArray<GtkWidget*, Cat> tabs;

    for (std::underlying_type_t<Cat> n = 0; n < xoj::to_underlying(Cat::ENUMERATOR_COUNT); n++) {
        Cat c = static_cast<Cat>(n);
        tabs[c] = gtk_list_box_new();
        GtkWidget* w = gtk_scrolled_window_new();
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(w), tabs[c]);
        gtk_notebook_append_page(notebook, w, gtk_label_new(labels[c].c_str()));
    }

    auto addEntry = [&tabs](GtkWidget* w, Cat c) {
        GtkWidget* row = gtk_list_box_row_new();
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), w);
        gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(row), false);
        gtk_list_box_append(GTK_LIST_BOX(tabs[c]), row);
    };

    for (auto& data: itemData) {
        addEntry(data.box.get(), data.item->getCategory());
    }

    for (auto& data: colorItemData) {
        addEntry(data.box.get(), Cat::COLORS);
    }

    // Prepare drop target on notebook so items dragged from toolbars onto the dialog are removed
    GtkDropTarget* dropTarget = gtk_drop_target_new(XOJ_TYPE_TOOL_ITEM_DRAG_DATA, GDK_ACTION_MOVE);
    g_signal_connect(dropTarget, "drop", G_CALLBACK(dropReceivedCb), this);
    gtk_widget_add_controller(GTK_WIDGET(notebook), GTK_EVENT_CONTROLLER(dropTarget));

    g_signal_connect_swapped(builder.get("btClose"), "clicked", G_CALLBACK(gtk_window_close), window.get());
    g_signal_connect_swapped(window.get(), "close-request",
                             G_CALLBACK(+[](ToolbarDragDropHandler* h) -> gboolean {
                                 h->toolbarConfigDialogClosed();
                                 return TRUE;
                             }),
                             handler);
}

ToolbarCustomizeDialog::~ToolbarCustomizeDialog() = default;

auto ToolbarCustomizeDialog::toolitemDragPrepare(GtkDragSource* /*source*/, double /*x*/, double /*y*/,
                                                 ToolItemDragData* data) -> GdkContentProvider* {
    g_return_val_if_fail(data != nullptr && data->item != nullptr, nullptr);
    auto it = ToolitemDragDrop::ToolItemDragDropData_new(data->item);
    return ToolbarDragDropHelper::createToolItemContentProvider(it.get());
}

void ToolbarCustomizeDialog::toolitemDragBegin(GtkDragSource* source, GdkDrag* /*drag*/, ToolItemDragData* data) {
    ToolItemDragCurrentData::setData(TOOL_ITEM_ITEM, -1, data->item);
    if (data->icon) {
        ToolbarDragDropHelper::setDragSourceIconFromWidget(source, data->icon);
    }
}

void ToolbarCustomizeDialog::toolitemDragEnd(GtkDragSource* /*source*/, GdkDrag* /*drag*/, gboolean /*deleteData*/,
                                             ToolItemDragData* /*data*/) {
    ToolItemDragCurrentData::clearData();
}

auto ToolbarCustomizeDialog::toolitemColorDragPrepare(GtkDragSource* /*source*/, double /*x*/, double /*y*/,
                                                      ColorToolItemDragData* data) -> GdkContentProvider* {
    g_return_val_if_fail(data != nullptr, nullptr);
    auto it = ToolitemDragDrop::ToolItemDragDropData_new(nullptr);
    it->type = TOOL_ITEM_COLOR;
    it->paletteColorIndex = data->paletteColorIndex;
    return ToolbarDragDropHelper::createToolItemContentProvider(it.get());
}

void ToolbarCustomizeDialog::toolitemColorDragBegin(GtkDragSource* source, GdkDrag* /*drag*/,
                                                    ColorToolItemDragData* data) {
    ToolItemDragCurrentData::setDataColor(-1, data->paletteColorIndex);

    auto namedColor = data->dlg->palette.getColorAt(data->paletteColorIndex);
    auto texture = ColorIcon::newGdkTexture(namedColor.getColor(), 16, true);
    if (texture) {
        gtk_drag_source_set_icon(source, GDK_PAINTABLE(texture.get()), 0, 0);
    }
}

void ToolbarCustomizeDialog::toolitemColorDragEnd(GtkDragSource* /*source*/, GdkDrag* /*drag*/, gboolean /*deleteData*/,
                                                  ColorToolItemDragData* /*data*/) {
    ToolItemDragCurrentData::clearData();
}

auto ToolbarCustomizeDialog::dropReceivedCb(GtkDropTarget* /*target*/, const GValue* value, double /*x*/, double /*y*/,
                                            ToolbarCustomizeDialog* /*dlg*/) -> gboolean {
    if (!G_VALUE_HOLDS(value, XOJ_TYPE_TOOL_ITEM_DRAG_DATA)) {
        return FALSE;
    }

    const auto* d = static_cast<const ToolItemDragDropData*>(g_value_get_boxed(value));
    g_return_val_if_fail(ToolitemDragDrop::checkToolItemDragDropData(d), FALSE);

    // Accepting the MOVE drop triggers drag-end(deleteData=TRUE) on the source ToolbarAdapter, removing the item
    return TRUE;
}

auto ToolbarCustomizeDialog::buildToolDataVector(const std::vector<std::unique_ptr<AbstractToolItem>>& tools)
        -> std::vector<ToolItemDragData> {
    // By reserving, we ensure no reallocation is done, so the pointer `&data` used below is not invalidated
    std::vector<ToolItemDragData> database;
    database.reserve(tools.size());
    for (auto&& item: tools) {
        std::string name = item->getToolDisplayName();
        GtkWidget* icon = item->getNewToolIcon(); /* floating */
        xoj_assert(icon);

        GtkWidget* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        gtk_box_append(GTK_BOX(box), icon);
        gtk_box_append(GTK_BOX(box), gtk_label_new(name.c_str()));

        auto& data = database.emplace_back();
        data.dlg = this;
        data.icon = icon;
        data.item = item.get();
        data.box.reset(box, xoj::util::adopt);

        GtkDragSource* source = gtk_drag_source_new();
        gtk_drag_source_set_actions(source, GDK_ACTION_MOVE);
        g_signal_connect(source, "prepare", G_CALLBACK(toolitemDragPrepare), &data);
        g_signal_connect(source, "drag-begin", G_CALLBACK(toolitemDragBegin), &data);
        g_signal_connect(source, "drag-end", G_CALLBACK(toolitemDragEnd), &data);
        gtk_widget_add_controller(box, GTK_EVENT_CONTROLLER(source));
    }
    return database;
}

auto ToolbarCustomizeDialog::buildColorDataVector(const Palette& palette) -> std::vector<ColorToolItemDragData> {
    // By reserving, we ensure no reallocation is done, so the pointer `&data` used below is not invalidated
    std::vector<ColorToolItemDragData> database;
    database.reserve(palette.size());
    for (size_t paletteColorIndex = 0; paletteColorIndex < palette.size(); paletteColorIndex++) {
        const NamedColor& namedColor = palette.getColorAt(paletteColorIndex);

        GtkWidget* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        gtk_box_append(GTK_BOX(box), ColorIcon::newGtkImage(namedColor.getColor(), 16, true));
        gtk_box_append(GTK_BOX(box), gtk_label_new(namedColor.getName().c_str()));

        auto& data = database.emplace_back();
        data.dlg = this;
        data.paletteColorIndex = paletteColorIndex;
        data.box.reset(box, xoj::util::adopt);

        GtkDragSource* source = gtk_drag_source_new();
        gtk_drag_source_set_actions(source, GDK_ACTION_MOVE);
        g_signal_connect(source, "prepare", G_CALLBACK(toolitemColorDragPrepare), &data);
        g_signal_connect(source, "drag-begin", G_CALLBACK(toolitemColorDragBegin), &data);
        g_signal_connect(source, "drag-end", G_CALLBACK(toolitemColorDragEnd), &data);
        gtk_widget_add_controller(box, GTK_EVENT_CONTROLLER(source));
    }
    return database;
}

void ToolbarCustomizeDialog::show(GtkWindow* parent) {
    gtk_window_set_transient_for(this->window.get(), parent);
    gtk_window_present(this->window.get());
}
