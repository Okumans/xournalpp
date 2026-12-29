#include "SidebarPreviewLayers.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>

#include "control/Control.h"
#include "control/layer/LayerController.h"
#include "gui/dialog/RenameLayerDialog.h"
#include "model/PageRef.h"
#include "model/XojPage.h"
#include "util/PopupWindowWrapper.h"
#include "util/Util.h"
#include "util/i18n.h"

#include "SidebarPreviewLayerEntry.h"

namespace {
constexpr SidebarPreviewBase::Menus MENUS{"PreviewLayersContextMenu", "btLayersMore", CommandMenu::LAYERS};
constexpr auto TOOLBAR_ID = "PreviewLayersToolbar";

struct XoppLayerDragPayload {
    Layer::Index layerId = 0;
};

GType layerDragPayloadType() {
    static GType type = g_boxed_type_register_static(
            "XoppLayerDragPayload",
            [](gpointer p) -> gpointer { return new XoppLayerDragPayload(*static_cast<XoppLayerDragPayload*>(p)); },
            [](gpointer p) { delete static_cast<XoppLayerDragPayload*>(p); });
    return type;
}
}  // namespace

SidebarPreviewLayers::SidebarPreviewLayers(Control* control, bool stacked):
        SidebarPreviewBase(control, MENUS, TOOLBAR_ID),
        lc(control->getLayerController()),
        stacked(stacked),
        iconNameHelper(control->getSettings()) {
    gtk_widget_add_css_class(this->mainBox.get(), "layers-sidebar");

    this->listBox = GTK_LIST_BOX(gtk_list_box_new());
    gtk_widget_set_name(GTK_WIDGET(this->listBox), "layersListBox");
    gtk_widget_add_css_class(GTK_WIDGET(this->listBox), "layers-list");
    gtk_list_box_set_selection_mode(this->listBox, GTK_SELECTION_NONE);
    this->reorder = std::make_unique<SidebarReorderDnd>(GTK_SCROLLED_WINDOW(this->scrollableBox.get()),
                                                        GTK_WIDGET(this->listBox), layerDragPayloadType(),
                                                        static_cast<SidebarReorderDnd::Client&>(*this));

    // Pinned Background footer below GtkScrolledWindow and separator (outside layersListBox)
    this->bgFooterContainer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(this->bgFooterContainer), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    gtk_box_insert_child_after(GTK_BOX(this->mainBox.get()), this->bgFooterContainer, this->scrollableBox.get());

    // Dedicated action group & popover for Background row (never touches active drawing layer!)
    this->bgActionGroup.reset(g_simple_action_group_new(), xoj::util::adopt);
    GSimpleAction* toggleBg = g_simple_action_new("toggle-visible", nullptr);
    g_signal_connect_swapped(toggleBg, "activate", G_CALLBACK(+[](SidebarPreviewLayers* self) {
                                 if (PageRef page = self->lc->getCurrentPage()) {
                                     self->lc->setLayerVisible(0, !page->isLayerVisible(0));
                                 }
                             }),
                             this);
    g_action_map_add_action(G_ACTION_MAP(this->bgActionGroup.get()), G_ACTION(toggleBg));
    g_object_unref(toggleBg);

    GSimpleAction* renameBg = g_simple_action_new("rename", nullptr);
    g_signal_connect_swapped(renameBg, "activate",
                             G_CALLBACK(+[](SidebarPreviewLayers* self) { self->openRenameDialog(0); }), this);
    g_action_map_add_action(G_ACTION_MAP(this->bgActionGroup.get()), G_ACTION(renameBg));
    g_object_unref(renameBg);

    gtk_widget_insert_action_group(this->mainBox.get(), "bg", G_ACTION_GROUP(this->bgActionGroup.get()));

    this->backgroundContextMenu.reset(GTK_POPOVER_MENU(gtk_popover_menu_new_from_model(nullptr)), xoj::util::adopt);
    gtk_popover_set_has_arrow(GTK_POPOVER(this->backgroundContextMenu.get()), FALSE);
    gtk_widget_set_parent(GTK_WIDGET(this->backgroundContextMenu.get()), this->mainBox.get());

    // Keyboard shortcuts on layersListBox
    GtkEventController* keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed",
                     G_CALLBACK(+[](GtkEventControllerKey*, guint keyval, guint, GdkModifierType state,
                                    gpointer data) -> gboolean {
                         auto* self = static_cast<SidebarPreviewLayers*>(data);
                         const GdkModifierType mods =
                                 static_cast<GdkModifierType>(state & gtk_accelerator_get_default_mod_mask());
                         if (mods == GDK_ALT_MASK && keyval == GDK_KEY_Up) {
                             self->lc->moveCurrentLayer(true);
                             return TRUE;
                         }
                         if (mods == GDK_ALT_MASK && keyval == GDK_KEY_Down) {
                             self->lc->moveCurrentLayer(false);
                             return TRUE;
                         }
                         if (mods == 0 && (keyval == GDK_KEY_Delete || keyval == GDK_KEY_BackSpace)) {
                             self->lc->deleteCurrentLayer();
                             return TRUE;
                         }
                         if (mods == 0 && keyval == GDK_KEY_F2) {
                             self->openRenameDialog(self->lc->getCurrentLayerId());
                             return TRUE;
                         }
                         return FALSE;
                     }),
                     this);
    gtk_widget_add_controller(GTK_WIDGET(this->listBox), keys);

    LayerCtrlListener::registerListener(lc);
}

SidebarPreviewLayers::~SidebarPreviewLayers() {
    this->bgEntry.reset();
    if (this->backgroundContextMenu) {
        gtk_widget_unparent(GTK_WIDGET(this->backgroundContextMenu.get()));
    }
}

void SidebarPreviewLayers::enableSidebar() {
    SidebarPreviewBase::enableSidebar();
    rebuildLayerMenu();
}

auto SidebarPreviewLayers::getName() -> std::string { return stacked ? _("Layerstack Preview") : _("Layer Preview"); }

auto SidebarPreviewLayers::getIconName() -> std::string {
    const char* icon = stacked ? "sidebar-layerstack" : "sidebar-layer";
    return this->iconNameHelper.iconName(icon);
}

void SidebarPreviewLayers::pageSizeChanged(size_t page) {
    if (page != this->lc->getCurrentPageId() || !enabled) {
        return;
    }
    updatePreviews();
}

void SidebarPreviewLayers::pageChanged(size_t page) {
    if (page != this->lc->getCurrentPageId() || !enabled) {
        return;
    }
    for (auto& p: this->previews) {
        p->repaint();
    }
    if (this->bgEntry) {
        this->bgEntry->repaint();
    }
}

void SidebarPreviewLayers::attachLayerRowControllers(SidebarPreviewLayerEntry* entry) {
    GtkWidget* row = entry->getRowWidget();

    // Primary click (single = activate layer, double = rename)
    GtkGesture* leftClick = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(leftClick), GDK_BUTTON_PRIMARY);
    g_signal_connect(leftClick, "pressed",
                     G_CALLBACK(+[](GtkGestureClick*, gint n_press, gdouble, gdouble, gpointer data) {
                         auto* entry = static_cast<SidebarPreviewLayerEntry*>(data);
                         if (n_press == 2) {
                             entry->sidebar->openRenameDialog(entry->getLayer());
                         } else if (n_press == 1) {
                             entry->sidebar->layerSelected(entry->getLayer());
                         }
                     }),
                     entry);
    gtk_widget_add_controller(row, GTK_EVENT_CONTROLLER(leftClick));

    // Secondary click (activates clicked layer and shows PreviewLayersContextMenu)
    GtkGesture* rightClick = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(rightClick), GDK_BUTTON_SECONDARY);
    g_signal_connect(
            rightClick, "pressed", G_CALLBACK(+[](GtkGestureClick* g, gint, gdouble x, gdouble y, gpointer data) {
                auto* entry = static_cast<SidebarPreviewLayerEntry*>(data);
                entry->sidebar->layerSelected(entry->getLayer());
                entry->sidebar->openPreviewContextMenu(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g)), x, y);
            }),
            entry);
    gtk_widget_add_controller(row, GTK_EVENT_CONTROLLER(rightClick));

    // Keyboard row shortcuts
    GtkEventController* rowKeys = gtk_event_controller_key_new();
    g_signal_connect(rowKeys, "key-pressed",
                     G_CALLBACK(+[](GtkEventControllerKey*, guint keyval, guint, GdkModifierType state,
                                    gpointer data) -> gboolean {
                         auto* entry = static_cast<SidebarPreviewLayerEntry*>(data);
                         const GdkModifierType mods =
                                 static_cast<GdkModifierType>(state & gtk_accelerator_get_default_mod_mask());
                         if (mods == 0 && (keyval == GDK_KEY_space || keyval == GDK_KEY_KP_Space)) {
                             gtk_widget_activate(entry->getVisButton());
                             return TRUE;
                         }
                         if (mods == 0 && keyval == GDK_KEY_F2) {
                             entry->sidebar->openRenameDialog(entry->getLayer());
                             return TRUE;
                         }
                         if (keyval == GDK_KEY_Menu || (mods == GDK_SHIFT_MASK && keyval == GDK_KEY_F10)) {
                             entry->sidebar->layerSelected(entry->getLayer());
                             entry->sidebar->openPreviewContextMenu(entry->getRowWidget(), 12.0, 12.0);
                             return TRUE;
                         }
                         return FALSE;
                     }),
                     entry);
    gtk_widget_add_controller(row, rowKeys);
}

void SidebarPreviewLayers::attachBackgroundControllers(SidebarPreviewLayerEntry* entry) {
    GtkWidget* row = entry->getRowWidget();

    // Double-click renames Background without changing active drawing layer
    GtkGesture* leftClick = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(leftClick), GDK_BUTTON_PRIMARY);
    g_signal_connect(leftClick, "pressed",
                     G_CALLBACK(+[](GtkGestureClick*, gint n_press, gdouble, gdouble, gpointer data) {
                         if (n_press == 2) {
                             static_cast<SidebarPreviewLayerEntry*>(data)->sidebar->openRenameDialog(0);
                         }
                     }),
                     entry);
    gtk_widget_add_controller(row, GTK_EVENT_CONTROLLER(leftClick));

    // Right-click opens dedicated Background context menu (never changes active layer!)
    GtkGesture* rightClick = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(rightClick), GDK_BUTTON_SECONDARY);
    g_signal_connect(rightClick, "pressed",
                     G_CALLBACK(+[](GtkGestureClick* g, gint, gdouble x, gdouble y, gpointer data) {
                         auto* entry = static_cast<SidebarPreviewLayerEntry*>(data);
                         entry->sidebar->openBackgroundContextMenu(
                                 gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g)), x, y);
                     }),
                     entry);
    gtk_widget_add_controller(row, GTK_EVENT_CONTROLLER(rightClick));

    GtkEventController* bgKeys = gtk_event_controller_key_new();
    g_signal_connect(bgKeys, "key-pressed",
                     G_CALLBACK(+[](GtkEventControllerKey*, guint keyval, guint, GdkModifierType state,
                                    gpointer data) -> gboolean {
                         auto* entry = static_cast<SidebarPreviewLayerEntry*>(data);
                         const GdkModifierType mods =
                                 static_cast<GdkModifierType>(state & gtk_accelerator_get_default_mod_mask());
                         if (mods == 0 && (keyval == GDK_KEY_space || keyval == GDK_KEY_KP_Space)) {
                             gtk_widget_activate(entry->getVisButton());
                             return TRUE;
                         }
                         if (mods == 0 && keyval == GDK_KEY_F2) {
                             entry->sidebar->openRenameDialog(0);
                             return TRUE;
                         }
                         if (keyval == GDK_KEY_Menu || (mods == GDK_SHIFT_MASK && keyval == GDK_KEY_F10)) {
                             entry->sidebar->openBackgroundContextMenu(entry->getRowWidget(), 12.0, 12.0);
                             return TRUE;
                         }
                         return FALSE;
                     }),
                     entry);
    gtk_widget_add_controller(row, bgKeys);
}

void SidebarPreviewLayers::updatePreviews() {
    // Also when the list is not rebuilt because it is not enabled: it is stale then
    this->reorder->cancelDrag();
    if (!enabled) {
        return;
    }

    PageRef page = lc->getCurrentPage();

    // New rows start with the picture of the row of the same layer, not with an empty one
    std::unordered_map<const Layer*, SidebarPreviewBaseEntry::Miniature> shown;
    const auto remember = [&](SidebarPreviewBaseEntry* entry) {
        if (entry && entry->getPage() == page) {
            shown.emplace(static_cast<SidebarPreviewLayerEntry*>(entry)->getLayerIdentity(), entry->getMiniature());
        }
    };
    for (const auto& entry: this->previews) {
        remember(entry.get());
    }
    remember(this->bgEntry.get());
    const auto restore = [&shown](SidebarPreviewLayerEntry& entry) {
        if (auto it = shown.find(entry.getLayerIdentity()); it != shown.end()) {
            entry.restoreMiniature(it->second);
        }
    };

    this->previews.clear();
    this->bgEntry.reset();
    this->selectedEntry = npos;

    if (!page) {
        return;
    }

    const Layer::Index layerCount = page->getLayerCount();
    // Drawing layers top-to-bottom: layerCount down to 1 inside layersListBox
    for (Layer::Index id = layerCount; id >= 1; --id) {
        const std::string name = lc->getLayerNameById(id);
        auto p = std::make_unique<SidebarPreviewLayerEntry>(this, page, id, name, this->stacked);
        restore(*p);
        attachLayerRowControllers(p.get());
        gtk_list_box_append(this->listBox, p->getRowWidget());
        this->previews.emplace_back(std::move(p));
    }

    // Pinned Background row (layerId == 0) outside layersListBox
    this->bgEntry = std::make_unique<SidebarPreviewLayerEntry>(this, page, 0, lc->getLayerNameById(0), this->stacked);
    restore(*this->bgEntry);
    attachBackgroundControllers(this->bgEntry.get());
    gtk_box_append(GTK_BOX(this->bgFooterContainer), this->bgEntry->getRowWidget());

    layout();
    layerVisibilityChanged();
    updateSelectedLayer();
}

void SidebarPreviewLayers::rebuildLayerMenu() {
    if (!enabled) {
        return;
    }
    updatePreviews();
}

void SidebarPreviewLayers::layerVisibilityChanged() {
    PageRef p = lc->getCurrentPage();
    if (!p) {
        return;
    }

    const Layer::Index count = p->getLayerCount();
    for (size_t i = 0; i < this->previews.size(); ++i) {
        const Layer::Index id = count - i;
        static_cast<SidebarPreviewLayerEntry*>(this->previews[i].get())->setVisibleState(p->isLayerVisible(id));
    }
    if (this->bgEntry) {
        this->bgEntry->setVisibleState(p->isLayerVisible(0));
    }
    updateSelectedLayer();
}

void SidebarPreviewLayers::updateSelectedLayer() {
    const Layer::Index activeId = lc->getCurrentLayerId();
    const size_t entryIndex =
            (activeId >= 1 && activeId <= this->previews.size()) ? (this->previews.size() - activeId) : npos;

    this->selectedEntry = entryIndex;
    for (size_t i = 0; i < this->previews.size(); ++i) {
        static_cast<SidebarPreviewLayerEntry*>(this->previews[i].get())->setActiveState(i == entryIndex);
    }
    if (entryIndex != npos) {
        requestScrollToPreview();
    }
}

void SidebarPreviewLayers::layerSelected(Layer::Index layerId) {
    if (layerId != 0) {
        lc->switchToLay(lc->getCurrentPage(), layerId);
        updateSelectedLayer();
    }
}

void SidebarPreviewLayers::layerVisibilityChanged(Layer::Index layerIndex, bool enabled) {
    lc->setLayerVisible(layerIndex, enabled);
}

void SidebarPreviewLayers::openRenameDialog(Layer::Index targetLayerId) {
    PageRef page = this->lc->getCurrentPage();
    if (!page || targetLayerId > page->getLayerCount()) {
        return;
    }
    xoj::popup::PopupWindowWrapper<RenameLayerDialog> dialog(this->control->getGladeSearchPath(), this->lc,
                                                             targetLayerId);
    dialog.show(this->control->getGtkWindow());
}

void SidebarPreviewLayers::openBackgroundContextMenu(GtkWidget* sourceWidget, double x, double y) {
    PageRef page = this->lc->getCurrentPage();
    const bool bgVisible = page ? page->isLayerVisible(0) : true;
    GMenu* menu = g_menu_new();
    g_menu_append(menu, bgVisible ? _("Hide Background") : _("Show Background"), "bg.toggle-visible");
    g_menu_append(menu, _("Rename Background…"), "bg.rename");
    gtk_popover_menu_set_menu_model(this->backgroundContextMenu.get(), G_MENU_MODEL(menu));
    g_object_unref(menu);

    graphene_point_t srcPt{static_cast<float>(x), static_cast<float>(y)};
    graphene_point_t dstPt{};
    if (sourceWidget && gtk_widget_compute_point(sourceWidget, this->mainBox.get(), &srcPt, &dstPt)) {
        GdkRectangle rect{static_cast<int>(dstPt.x), static_cast<int>(dstPt.y), 1, 1};
        gtk_popover_set_pointing_to(GTK_POPOVER(this->backgroundContextMenu.get()), &rect);
    }
    gtk_popover_popup(GTK_POPOVER(this->backgroundContextMenu.get()));
}

Layer::Index SidebarPreviewLayers::layerOfRow(GtkWidget* row) const {
    return this->previews.size() - static_cast<size_t>(gtk_list_box_row_get_index(GTK_LIST_BOX_ROW(row)));
}

GdkContentProvider* SidebarPreviewLayers::prepareDrag(GtkWidget* item) {
    XoppLayerDragPayload payload{layerOfRow(item)};
    return gdk_content_provider_new_typed(layerDragPayloadType(), &payload);
}

void SidebarPreviewLayers::dragStarted(GtkWidget* item) {
    this->activeDraggedLayerId = layerOfRow(item);
    const auto row = static_cast<size_t>(gtk_list_box_row_get_index(GTK_LIST_BOX_ROW(item)));
    static_cast<SidebarPreviewLayerEntry*>(this->previews[row].get())->setDragging(true);
}

GtkWidget* SidebarPreviewLayers::createDragIcon(GtkWidget* item) const {
    const auto row = static_cast<size_t>(gtk_list_box_row_get_index(GTK_LIST_BOX_ROW(item)));
    return static_cast<SidebarPreviewLayerEntry*>(this->previews[row].get())->createDragIcon();
}

void SidebarPreviewLayers::dragEnded() {
    for (auto& preview: this->previews) {
        static_cast<SidebarPreviewLayerEntry*>(preview.get())->setDragging(false);
    }
    this->activeDraggedLayerId = 0;
}

bool SidebarPreviewLayers::isNoOpMove(Layer::Index layerId, size_t visualGap) const {
    const size_t n = this->previews.size();
    if (layerId == 0 || layerId > n || n < 2) {
        return true;
    }
    const size_t oldRow = n - layerId;
    return visualGap == oldRow || visualGap == oldRow + 1;
}

std::optional<SidebarReorderDnd::Line> SidebarPreviewLayers::getDropLine(const GValue* value, double, double y) const {
    const auto* payload = value ? static_cast<const XoppLayerDragPayload*>(g_value_get_boxed(value)) : nullptr;
    const auto [gap, lineY] = findGap(y);
    if (isNoOpMove(payload ? payload->layerId : this->activeDraggedLayerId, gap)) {
        return std::nullopt;
    }
    const double x1 = 6.0;
    const double x2 = std::max(x1 + 10.0, this->reorder->getWidth() - 6.0);
    return SidebarReorderDnd::Line{x1, lineY, x2, lineY};
}

bool SidebarPreviewLayers::drop(const GValue* value, double, double y) {
    const auto* payload = static_cast<const XoppLayerDragPayload*>(g_value_get_boxed(value));
    if (!payload) {
        return false;
    }
    return moveLayerToGap(payload->layerId, findGap(y).first);
}

bool SidebarPreviewLayers::moveLayerToGap(Layer::Index draggedLayerId, size_t visualGap) {
    const size_t n = this->previews.size();
    const size_t gap = std::min(visualGap, n);
    if (isNoOpMove(draggedLayerId, gap)) {
        return false;
    }
    const size_t oldRow = n - draggedLayerId;
    // Removing oldRow shifts gaps below it up by 1; targetRow is the final 0-based top-down row index.
    const size_t targetRow = (gap > oldRow) ? (gap - 1) : gap;
    this->lc->moveLayerTo(draggedLayerId, n - targetRow);
    return true;
}

std::pair<size_t, double> SidebarPreviewLayers::findGap(double y) const {
    double lineY = 4.0;
    const size_t n = this->previews.size();
    for (size_t i = 0; i < n; ++i) {
        GtkWidget* row = static_cast<SidebarPreviewLayerEntry*>(this->previews[i].get())->getRowWidget();
        if (const auto b = this->reorder->getBounds(row)) {
            if (y < b->origin.y + b->size.height * 0.5) {
                return {i, b->origin.y};
            }
            lineY = b->origin.y + b->size.height;
        }
    }
    return {n, lineY};
}
