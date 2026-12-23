#include "SidebarPreviewLayerEntry.h"

#include <algorithm>
#include <string>

#include "model/XojPage.h"
#include "util/GtkUtil.h"
#include "util/PlaceholderString.h"
#include "util/i18n.h"

#include "SidebarPreviewLayers.h"

namespace {
constexpr double MAX_LAYER_THUMB_W = 34.0;
constexpr double MAX_LAYER_THUMB_H = 44.0;
constexpr int ROW_SPACING = 6;
constexpr int DRAG_ICON_MAX_CHARS = 24;
}  // namespace

SidebarPreviewLayerEntry::SidebarPreviewLayerEntry(SidebarPreviewLayers* sidebar, const PageRef& page,
                                                   Layer::Index layerId, const std::string& layerName, bool stacked):
        SidebarPreviewBaseEntry(sidebar, page),
        sidebar(sidebar),
        layerId(layerId),
        layerName(layerName),
        stacked(stacked) {
    this->layerIdentity = layerId == 0 ? nullptr : page->getLayersView()[layerId - 1];
    // The role lets screen readers read the label of the background row, which is no list row
    auto* rowBox = GTK_WIDGET(g_object_new(GTK_TYPE_BOX, "orientation", GTK_ORIENTATION_HORIZONTAL, "spacing",
                                           ROW_SPACING, "accessible-role", GTK_ACCESSIBLE_ROLE_GROUP, nullptr));
    if (layerId == 0) {
        gtk_widget_add_css_class(rowBox, "layer-row");
        gtk_widget_add_css_class(rowBox, "layer-background-row");
        gtk_widget_set_name(rowBox, "layerBackgroundRow");
        gtk_widget_set_focusable(rowBox, TRUE);

        GtkWidget* spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_set_size_request(spacer, 12, -1);
        gtk_box_append(GTK_BOX(rowBox), spacer);
    } else {
        gtk_widget_add_css_class(rowBox, "layer-row-box");

        GtkWidget* grip = gtk_image_new_from_icon_name("list-drag-handle-symbolic");
        gtk_image_set_pixel_size(GTK_IMAGE(grip), 12);
        gtk_widget_add_css_class(grip, "layer-drag-handle");
        gtk_widget_set_cursor_from_name(grip, "grab");
        gtk_box_append(GTK_BOX(rowBox), grip);
    }

    // Crisp aspect-fitted miniature frame (max 34x44px)
    this->thumbFrame = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(this->thumbFrame, "layer-thumb-frame");
    gtk_widget_set_overflow(this->thumbFrame, GTK_OVERFLOW_HIDDEN);
    gtk_widget_set_valign(this->thumbFrame, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(this->thumbFrame), this->button.get());
    gtk_box_append(GTK_BOX(rowBox), this->thumbFrame);

    // Label block
    this->nameLabel = gtk_label_new(layerName.c_str());
    gtk_widget_add_css_class(this->nameLabel, "layer-name");
    gtk_label_set_xalign(GTK_LABEL(this->nameLabel), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(this->nameLabel), PANGO_ELLIPSIZE_END);
    gtk_label_set_single_line_mode(GTK_LABEL(this->nameLabel), TRUE);
    xoj::util::gtk::setTooltipWhenEllipsized(GTK_LABEL(this->nameLabel));

    if (layerId == 0 && layerName != _("Background")) {
        GtkWidget* labelCol = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
        gtk_widget_set_hexpand(labelCol, TRUE);
        gtk_widget_set_valign(labelCol, GTK_ALIGN_CENTER);
        gtk_box_append(GTK_BOX(labelCol), this->nameLabel);

        GtkWidget* sub = gtk_label_new(_("Background"));
        gtk_widget_add_css_class(sub, "caption");
        gtk_widget_add_css_class(sub, "dim-label");
        gtk_label_set_xalign(GTK_LABEL(sub), 0.0f);
        gtk_box_append(GTK_BOX(labelCol), sub);
        gtk_box_append(GTK_BOX(rowBox), labelCol);
    } else {
        gtk_widget_set_hexpand(this->nameLabel, TRUE);
        gtk_box_append(GTK_BOX(rowBox), this->nameLabel);
    }

    // Visibility toggle button (eye icon)
    this->visButton = gtk_toggle_button_new();
    gtk_button_set_icon_name(GTK_BUTTON(this->visButton), "view-reveal-symbolic");
    gtk_widget_add_css_class(this->visButton, "layer-vis-btn");
    gtk_widget_add_css_class(this->visButton, "flat");
    gtk_widget_add_css_class(this->visButton, "circular");
    gtk_widget_set_valign(this->visButton, GTK_ALIGN_CENTER);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(this->visButton), TRUE);
    this->visToggleId = g_signal_connect(this->visButton, "toggled", G_CALLBACK(+[](GtkToggleButton* btn, gpointer d) {
                                             auto* self = static_cast<SidebarPreviewLayerEntry*>(d);
                                             const bool vis = gtk_toggle_button_get_active(btn);
                                             self->setVisibleState(vis);
                                             self->sidebar->layerVisibilityChanged(self->layerId, vis);
                                         }),
                                         this);
    gtk_box_append(GTK_BOX(rowBox), this->visButton);

    if (layerId == 0) {
        this->rowWidget = rowBox;
    } else {
        GtkWidget* row = gtk_list_box_row_new();
        gtk_widget_add_css_class(row, "layer-row");
        gtk_widget_set_focusable(row, TRUE);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), rowBox);
        this->rowWidget = row;
    }

    // Size now that subclass vtable is ready
    updateSize();
    updateA11y();
}

SidebarPreviewLayerEntry::~SidebarPreviewLayerEntry() {
    if (this->visToggleId != 0 && this->visButton) {
        g_signal_handler_disconnect(this->visButton, this->visToggleId);
        this->visToggleId = 0;
    }
    if (this->rowWidget) {
        if (GtkWidget* parent = gtk_widget_get_parent(this->rowWidget)) {
            if (GTK_IS_LIST_BOX(parent)) {
                gtk_list_box_remove(GTK_LIST_BOX(parent), this->rowWidget);
            } else if (GTK_IS_BOX(parent)) {
                gtk_box_remove(GTK_BOX(parent), this->rowWidget);
            }
        }
        this->rowWidget = nullptr;
    }
}

double SidebarPreviewLayerEntry::getPreviewZoom() const {
    const double w = std::max(1.0, this->page->getWidth());
    const double h = std::max(1.0, this->page->getHeight());
    return std::min(MAX_LAYER_THUMB_W / w, MAX_LAYER_THUMB_H / h);
}

auto SidebarPreviewLayerEntry::getRenderType() const -> PreviewRenderType {
    return stacked ? RENDER_TYPE_PAGE_LAYERSTACK : RENDER_TYPE_PAGE_LAYER;
}

auto SidebarPreviewLayerEntry::getLayer() const -> Layer::Index { return this->layerId; }

auto SidebarPreviewLayerEntry::getWidget() const -> GtkWidget* { return this->rowWidget; }

void SidebarPreviewLayerEntry::setVisibleState(bool visible) {
    this->visibleState = visible;
    g_signal_handler_block(this->visButton, this->visToggleId);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(this->visButton), visible);
    g_signal_handler_unblock(this->visButton, this->visToggleId);

    gtk_button_set_icon_name(GTK_BUTTON(this->visButton), visible ? "view-reveal-symbolic" : "view-conceal-symbolic");
    const std::string tip = this->layerId == 0 ? (visible ? _("Hide Background") : _("Show Background")) :
                                                 (visible ? _("Hide Layer") : _("Show Layer"));
    gtk_widget_set_tooltip_text(this->visButton, tip.c_str());

    if (visible) {
        gtk_widget_remove_css_class(this->rowWidget, "is-hidden");
    } else {
        gtk_widget_add_css_class(this->rowWidget, "is-hidden");
    }
    updateA11y();
}

void SidebarPreviewLayerEntry::setActiveState(bool active) {
    this->activeState = active;
    this->selected = active;
    if (this->layerId == 0) {
        return;
    }
    if (active) {
        gtk_widget_add_css_class(this->rowWidget, "is-active");
    } else {
        gtk_widget_remove_css_class(this->rowWidget, "is-active");
    }
    updateA11y();
}

void SidebarPreviewLayerEntry::setDragging(bool dragging) {
    if (dragging) {
        gtk_widget_add_css_class(this->rowWidget, "dnd-dragging");
    } else {
        gtk_widget_remove_css_class(this->rowWidget, "dnd-dragging");
    }
}

GtkWidget* SidebarPreviewLayerEntry::createDragIcon() {
    GtkWidget* icon = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, ROW_SPACING);
    gtk_widget_add_css_class(icon, "layer-drag-icon");
    GtkWidget* frame = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(frame, "layer-thumb-frame");
    gtk_widget_set_overflow(frame, GTK_OVERFLOW_HIDDEN);
    gtk_box_append(GTK_BOX(frame), createThumbnailCopy(1.0));
    gtk_box_append(GTK_BOX(icon), frame);

    GtkWidget* name = gtk_label_new(this->layerName.c_str());
    gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(name), DRAG_ICON_MAX_CHARS);
    gtk_box_append(GTK_BOX(icon), name);
    return icon;
}

void SidebarPreviewLayerEntry::setLayerName(const std::string& name) {
    this->layerName = name;
    gtk_label_set_text(GTK_LABEL(this->nameLabel), name.c_str());
    updateA11y();
}

void SidebarPreviewLayerEntry::updateA11y() {
    if (!this->rowWidget) {
        return;
    }
    std::string rowLabel = this->layerName;
    if (this->layerId == 0 && this->layerName != _("Background")) {
        rowLabel = FS(_F("Background, {1}") % rowLabel);
    }
    if (this->activeState && this->layerId != 0) {
        rowLabel = FS(_F("{1}, active") % rowLabel);
    }
    if (!this->visibleState) {
        rowLabel = FS(_F("{1}, hidden") % rowLabel);
    }
    gtk_accessible_update_property(GTK_ACCESSIBLE(this->rowWidget), GTK_ACCESSIBLE_PROPERTY_LABEL, rowLabel.c_str(),
                                   -1);

    const std::string visLabel =
            this->visibleState ? FS(_F("Hide {1}") % this->layerName) : FS(_F("Show {1}") % this->layerName);
    gtk_accessible_update_property(GTK_ACCESSIBLE(this->visButton), GTK_ACCESSIBLE_PROPERTY_LABEL, visLabel.c_str(),
                                   -1);
    gtk_accessible_update_state(GTK_ACCESSIBLE(this->visButton), GTK_ACCESSIBLE_STATE_PRESSED, this->visibleState, -1);
}
