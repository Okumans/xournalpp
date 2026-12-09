#include "ToolbarAdapter.h"

#include <utility>  // for move

#include <glib-object.h>  // for G_CALLBACK

#include "control/Control.h"                           // for Control
#include "control/settings/Settings.h"                 // for Settings
#include "gui/MainWindow.h"                            // for MainWindow
#include "gui/ToolitemDragDrop.h"                      // for ToolItemDragDropData
#include "gui/toolbarMenubar/AbstractToolItem.h"       // for AbstractToolItem
#include "gui/toolbarMenubar/ColorToolItem.h"          // for ColorToolItem
#include "gui/toolbarMenubar/ToolMenuHandler.h"        // for ToolMenuHandler
#include "gui/toolbarMenubar/icon/ColorIcon.h"         // for ColorIcon
#include "gui/toolbarMenubar/model/ToolbarData.h"      // for ToolbarData
#include "util/Assert.h"                               // for xoj_assert
#include "util/NamedColor.h"                           // for NamedColor
#include "util/PlaceholderString.h"                    // for PlaceholderString
#include "util/i18n.h"

#include "ToolItemDragCurrentData.h"  // for ToolItemDragCurrentData
#include "ToolbarDragDropHelper.h"    // for createToolItemContentProvider

using std::string;

namespace {
constexpr const char* DRAG_SOURCE_KEY = "xoj-toolbar-drag-source";
}  // namespace

ToolbarAdapter::ToolbarAdapter(GtkWidget* toolbar, string toolbarName, ToolMenuHandler* toolHandler,
                               MainWindow* window):
        palette(toolHandler->getControl()->getPalette()) {
    this->w = toolbar;
    g_object_ref(this->w);
    this->toolbarName = std::move(toolbarName);
    this->window = window;

    // Prepare drop target on the GtkBox toolbar
    this->dropTarget = gtk_drop_target_new(XOJ_TYPE_TOOL_ITEM_DRAG_DATA, GDK_ACTION_MOVE);
    g_signal_connect(this->dropTarget, "motion", G_CALLBACK(toolbarDragMotionCb), this);
    g_signal_connect(this->dropTarget, "leave", G_CALLBACK(toolbarDragLeaveCb), this);
    g_signal_connect(this->dropTarget, "drop", G_CALLBACK(toolbarDropCb), this);
    gtk_widget_add_controller(toolbar, GTK_EVENT_CONTROLLER(this->dropTarget));

    showToolbar();
    prepareToolItems();

    gtk_widget_add_css_class(w, "editing");
}

ToolbarAdapter::~ToolbarAdapter() {
    clearDropHighlight();

    if (this->dropTarget) {
        gtk_widget_remove_controller(this->w, GTK_EVENT_CONTROLLER(this->dropTarget));
        this->dropTarget = nullptr;
    }

    cleanupToolbars();

    gtk_widget_remove_css_class(w, "editing");

    g_object_unref(this->w);
}

void ToolbarAdapter::cleanupToolbars() {
    bool hasItems = false;
    for (GtkWidget* child = gtk_widget_get_first_child(this->w); child != nullptr;
         child = gtk_widget_get_next_sibling(child)) {
        if (child == this->dropHighlight) {
            continue;
        }
        hasItems = true;
        cleanToolItem(child);
    }

    if (!hasItems) {
        gtk_widget_set_visible(this->w, false);
    }
}

void ToolbarAdapter::prepareToolItems() {
    for (GtkWidget* child = gtk_widget_get_first_child(this->w); child != nullptr;
         child = gtk_widget_get_next_sibling(child)) {
        if (child == this->dropHighlight) {
            continue;
        }
        prepareToolItem(child);
    }
}

void ToolbarAdapter::cleanToolItem(GtkWidget* it) {
    gtk_widget_set_cursor(it, nullptr);

    if (auto* source = static_cast<GtkDragSource*>(g_object_get_data(G_OBJECT(it), DRAG_SOURCE_KEY))) {
        g_object_set_data(G_OBJECT(it), DRAG_SOURCE_KEY, nullptr);
        gtk_widget_remove_controller(it, GTK_EVENT_CONTROLLER(source));
    }
}

void ToolbarAdapter::prepareToolItem(GtkWidget* it) {
    cleanToolItem(it);

    gtk_widget_set_cursor_from_name(it, "grab");

    GtkDragSource* source = gtk_drag_source_new();
    gtk_drag_source_set_actions(source, GDK_ACTION_MOVE);
    // Capture phase ensures drags start even over interactive child buttons/spinners
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(source), GTK_PHASE_CAPTURE);

    g_signal_connect(source, "prepare", G_CALLBACK(toolitemDragPrepare), this);
    g_signal_connect(source, "drag-begin", G_CALLBACK(toolitemDragBegin), this);
    g_signal_connect(source, "drag-end", G_CALLBACK(toolitemDragEnd), this);

    gtk_widget_add_controller(it, GTK_EVENT_CONTROLLER(source));
    g_object_set_data(G_OBJECT(it), DRAG_SOURCE_KEY, source);
}

void ToolbarAdapter::showToolbar() {
    // force the toolbar to be shown even if empty
    gtk_widget_set_visible(this->w, true);
}

void ToolbarAdapter::clearDropHighlight() {
    if (this->dropHighlight) {
        gtk_box_remove(GTK_BOX(this->w), this->dropHighlight);
        this->dropHighlight = nullptr;
    }
}

void ToolbarAdapter::insertWidgetAt(GtkWidget* child, int pos) {
    GtkWidget* prev = nullptr;
    int idx = 0;
    for (GtkWidget* cur = gtk_widget_get_first_child(this->w); cur != nullptr && idx < pos;
         cur = gtk_widget_get_next_sibling(cur)) {
        if (cur == this->dropHighlight || cur == child) {
            continue;
        }
        prev = cur;
        idx++;
    }

    if (gtk_widget_get_parent(child) == this->w) {
        gtk_box_reorder_child_after(GTK_BOX(this->w), child, prev);
    } else {
        gtk_box_insert_child_after(GTK_BOX(this->w), child, prev);
    }
}

void ToolbarAdapter::updateDropHighlight(int pos) {
    if (!this->dropHighlight) {
        const ToolItemDragDropData* d = ToolItemDragCurrentData::getData();
        GtkWidget* iconWidget = nullptr;
        if (d != nullptr) {
            if (d->type == TOOL_ITEM_ITEM && d->item != nullptr) {
                iconWidget = d->item->getNewToolIcon();
            } else if (d->type == TOOL_ITEM_COLOR) {
                auto namedColor = this->palette.getColorAt(d->paletteColorIndex);
                iconWidget = ColorIcon::newGtkImage(namedColor.getColor(), 16, true);
            }
        }

        GtkWidget* frame = gtk_frame_new(nullptr);
        gtk_widget_add_css_class(frame, "drop-highlight");
        gtk_widget_set_opacity(frame, 0.5);
        if (iconWidget) {
            gtk_frame_set_child(GTK_FRAME(frame), iconWidget);
        }
        this->dropHighlight = frame;
    }

    insertWidgetAt(this->dropHighlight, pos);
}

auto ToolbarAdapter::toolitemDragPrepare(GtkDragSource* source, double /*x*/, double /*y*/,
                                         ToolbarAdapter* /*adapter*/) -> GdkContentProvider* {
    GtkWidget* widget = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(source));
    ToolItemDragDropData* data = ToolitemDragDrop::metadataGetMetadata(widget);
    g_return_val_if_fail(data != nullptr, nullptr);
    return ToolbarDragDropHelper::createToolItemContentProvider(data);
}

void ToolbarAdapter::toolitemDragBegin(GtkDragSource* source, GdkDrag* /*drag*/, ToolbarAdapter* /*adapter*/) {
    GtkWidget* widget = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(source));
    ToolItemDragDropData* data = ToolitemDragDrop::metadataGetMetadata(widget);
    g_return_if_fail(data != nullptr);
    ToolItemDragCurrentData::setData(data);

    ToolbarDragDropHelper::setDragSourceIconFromWidget(source, widget);
    gtk_widget_set_visible(widget, false);
}

void ToolbarAdapter::toolitemDragEnd(GtkDragSource* source, GdkDrag* /*drag*/, gboolean deleteData,
                                     ToolbarAdapter* adapter) {
    GtkWidget* widget = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(source));
    ToolItemDragCurrentData::clearData();

    if (deleteData) {
        ToolItemDragDropData* data = ToolitemDragDrop::metadataGetMetadata(widget);
        if (data != nullptr) {
            adapter->removeFromToolbar(data->item, adapter->toolbarName, data->id);
        }
        adapter->cleanToolItem(widget);
        if (gtk_widget_get_parent(widget) == adapter->w) {
            gtk_box_remove(GTK_BOX(adapter->w), widget);
        }
    } else {
        gtk_widget_set_visible(widget, true);
    }
}

void ToolbarAdapter::removeFromToolbar(AbstractToolItem* item, const string& toolbarName, int id) {
    ToolbarData* d = this->window->getSelectedToolbar();
    if (d->removeItemByID(toolbarName, id)) {
        if (item != nullptr) {
            g_message(
                    "%s",
                    FS(_F("Removed tool item {1} from Toolbar {2} ID {3}") % item->getId() % toolbarName % id).c_str());
        } else {
            g_message("%s", FS(_F("Removed tool item from Toolbar {1} ID {2}") % toolbarName % id).c_str());
        }
    } else {
        if (item != nullptr) {
            g_message("%s", FS(_F("Could not remove tool item {1} from Toolbar {2} on position {3}") % item->getId() %
                               toolbarName % id)
                                    .c_str());
        } else {
            g_message("%s",
                      FS(_F("Could not remove tool item from Toolbar {1} on position {2}") % toolbarName % id).c_str());
        }
    }
}

auto ToolbarAdapter::toolbarDragMotionCb(GtkDropTarget* /*target*/, double x, double y, ToolbarAdapter* adapter)
        -> GdkDragAction {
    int pos = adapter->toolbarGetDropIndex(x, y);
    adapter->updateDropHighlight(pos);
    return GDK_ACTION_MOVE;
}

void ToolbarAdapter::toolbarDragLeaveCb(GtkDropTarget* /*target*/, ToolbarAdapter* adapter) {
    adapter->clearDropHighlight();
}

auto ToolbarAdapter::toolbarDropCb(GtkDropTarget* /*target*/, const GValue* value, double x, double y,
                                   ToolbarAdapter* adapter) -> gboolean {
    adapter->clearDropHighlight();

    if (!G_VALUE_HOLDS(value, XOJ_TYPE_TOOL_ITEM_DRAG_DATA)) {
        return FALSE;
    }

    const auto* d = static_cast<const ToolItemDragDropData*>(g_value_get_boxed(value));
    g_return_val_if_fail(ToolitemDragDrop::checkToolItemDragDropData(d), FALSE);

    const bool horizontal = gtk_orientable_get_orientation(GTK_ORIENTABLE(adapter->w)) == GTK_ORIENTATION_HORIZONTAL;
    const int pos = adapter->toolbarGetDropIndex(x, y);

    if (d->type == TOOL_ITEM_ITEM) {
        auto it = d->item->createToolItem(horizontal);

        adapter->insertWidgetAt(it.get(), pos);
        adapter->prepareToolItem(it.get());

        ToolbarData* tb = adapter->window->getSelectedToolbar();
        const char* name = adapter->window->getToolbarName(adapter->w);

        string id = d->item->getId();

        int newId = tb->insertItem(name, id, pos);
        ToolitemDragDrop::attachMetadata(it.get(), newId, d->item);
        return TRUE;
    } else if (d->type == TOOL_ITEM_COLOR) {
        const auto& r = adapter->window->getControl()->getSettings()->getRecolorParameters();
        auto recolor = r.recolorizeMainView ? std::make_optional(r.recolor) : std::nullopt;

        auto namedColor = adapter->palette.getColorAt(d->paletteColorIndex);
        auto item = std::make_unique<ColorToolItem>(namedColor, recolor);

        auto it = item->createToolItem(horizontal);

        adapter->insertWidgetAt(it.get(), pos);
        adapter->prepareToolItem(it.get());

        ToolbarData* tb = adapter->window->getSelectedToolbar();
        const char* name = adapter->window->getToolbarName(adapter->w);

        string id = item->getId();

        int newId = tb->insertItem(name, id, pos);
        ToolitemDragDrop::attachMetadataColor(it.get(), newId, d->paletteColorIndex, item.get());

        adapter->window->getToolMenuHandler()->addColorToolItem(std::move(item));
        return TRUE;
    }

    g_warning("toolbarDropCb: ToolItemType %i not handled!", d->type);
    return FALSE;
}

auto ToolbarAdapter::toolbarGetDropIndex(double x, double y) const -> int {
    const bool horizontal = gtk_orientable_get_orientation(GTK_ORIENTABLE(this->w)) == GTK_ORIENTATION_HORIZONTAL;
    int index = 0;

    for (GtkWidget* child = gtk_widget_get_first_child(this->w); child != nullptr;
         child = gtk_widget_get_next_sibling(child)) {
        if (child == this->dropHighlight) {
            continue;
        }
        if (!gtk_widget_get_visible(child)) {
            index++;
            continue;
        }

        graphene_rect_t bounds;
        if (gtk_widget_compute_bounds(child, this->w, &bounds)) {
            const double midpoint = horizontal ? (bounds.origin.x + bounds.size.width * 0.5) :
                                                 (bounds.origin.y + bounds.size.height * 0.5);
            const double coord = horizontal ? x : y;
            if (coord < midpoint) {
                return index;
            }
        }
        index++;
    }

    return index;
}
