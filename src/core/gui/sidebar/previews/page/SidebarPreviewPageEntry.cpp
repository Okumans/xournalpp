#include "SidebarPreviewPageEntry.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "control/Control.h"
#include "control/settings/Settings.h"
#include "gui/sidebar/previews/page/SidebarPreviewPages.h"
#include "model/XojPage.h"
#include "util/PlaceholderString.h"
#include "util/i18n.h"

namespace {
/// A card of this width fits in the narrowest sidebar next to a scrollbar that takes its own place
constexpr double MAX_PAGE_THUMB_W = 128.0;
constexpr double MAX_PAGE_THUMB_H = 188.0;
}  // namespace

SidebarPreviewPageEntry::SidebarPreviewPageEntry(SidebarPreviewPages* sidebar, const PageRef& page, size_t index):
        SidebarPreviewBaseEntry(sidebar, page), sidebar(sidebar), index(index) {
    this->cardBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_add_css_class(this->cardBox, "page-preview-card");

    GtkWidget* overlay = gtk_overlay_new();
    gtk_widget_add_css_class(overlay, "page-thumb-wrap");
    gtk_widget_set_halign(overlay, GTK_ALIGN_CENTER);
    // Pages of different formats in one row: the numbers line up
    gtk_widget_set_valign(overlay, GTK_ALIGN_END);
    gtk_widget_set_vexpand(overlay, TRUE);

    this->thumbFrame = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(this->thumbFrame, "page-thumb-frame");
    gtk_widget_set_overflow(this->thumbFrame, GTK_OVERFLOW_HIDDEN);
    gtk_box_append(GTK_BOX(this->thumbFrame), this->button.get());
    gtk_overlay_set_child(GTK_OVERLAY(overlay), this->thumbFrame);

    // Multi-selection check badge (top-right, visible only when multi-selected)
    this->selectBadge = gtk_image_new_from_icon_name("object-select-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(this->selectBadge), 12);
    gtk_widget_add_css_class(this->selectBadge, "page-select-badge");
    gtk_widget_set_halign(this->selectBadge, GTK_ALIGN_END);
    gtk_widget_set_valign(this->selectBadge, GTK_ALIGN_START);
    gtk_widget_set_margin_top(this->selectBadge, 4);
    gtk_widget_set_margin_end(this->selectBadge, 4);
    gtk_widget_set_can_target(this->selectBadge, FALSE);
    gtk_widget_set_visible(this->selectBadge, FALSE);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), this->selectBadge);

    // Corner number overlay (for Circular/Square numbering styles)
    this->numberOverlay = gtk_label_new(std::to_string(index + 1).c_str());
    gtk_widget_add_css_class(this->numberOverlay, "page-number-overlay");
    gtk_widget_add_css_class(this->numberOverlay, "numeric");
    gtk_widget_set_halign(this->numberOverlay, GTK_ALIGN_END);
    gtk_widget_set_valign(this->numberOverlay, GTK_ALIGN_END);
    gtk_widget_set_margin_end(this->numberOverlay, 4);
    gtk_widget_set_margin_bottom(this->numberOverlay, 4);
    gtk_widget_set_can_target(this->numberOverlay, FALSE);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), this->numberOverlay);

    gtk_box_append(GTK_BOX(this->cardBox), overlay);

    // Below-preview tabular number label
    this->numberLabel = gtk_label_new(std::to_string(index + 1).c_str());
    gtk_widget_add_css_class(this->numberLabel, "page-number-label");
    gtk_widget_add_css_class(this->numberLabel, "caption");
    gtk_widget_add_css_class(this->numberLabel, "numeric");
    gtk_widget_set_halign(this->numberLabel, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(this->cardBox), this->numberLabel);

    this->flowChild = gtk_flow_box_child_new();
    gtk_widget_add_css_class(this->flowChild, "page-preview-item");
    gtk_widget_set_focusable(this->flowChild, TRUE);
    gtk_flow_box_child_set_child(GTK_FLOW_BOX_CHILD(this->flowChild), this->cardBox);

    // Size now that the subclass vtable is live
    updateSize();
    updateNumberingStyle();
    updateA11y();
}

SidebarPreviewPageEntry::~SidebarPreviewPageEntry() {
    if (this->flowChild) {
        if (GtkWidget* parent = gtk_widget_get_parent(this->flowChild); parent && GTK_IS_FLOW_BOX(parent)) {
            gtk_flow_box_remove(GTK_FLOW_BOX(parent), this->flowChild);
        }
        this->flowChild = nullptr;
    }
}

double SidebarPreviewPageEntry::getPreviewZoom() const {
    const double baseZoom = this->sidebar->getZoom();
    const double w = std::max(1.0, this->page->getWidth());
    const double h = std::max(1.0, this->page->getHeight());
    return std::min({baseZoom, MAX_PAGE_THUMB_W / w, MAX_PAGE_THUMB_H / h});
}

void SidebarPreviewPageEntry::updateSize() {
    SidebarPreviewBaseEntry::updateSize();
    {
        std::lock_guard lock(this->drawingMutex);
        this->buffer.reset();
    }
}

GtkWidget* SidebarPreviewPageEntry::getWidget() const { return this->flowChild; }

auto SidebarPreviewPageEntry::getRenderType() const -> PreviewRenderType { return RENDER_TYPE_PAGE_PREVIEW; }

void SidebarPreviewPageEntry::setIndex(size_t newIndex) {
    this->index = newIndex;
    const std::string num = std::to_string(newIndex + 1);
    if (this->numberLabel) {
        gtk_label_set_text(GTK_LABEL(this->numberLabel), num.c_str());
    }
    if (this->numberOverlay) {
        gtk_label_set_text(GTK_LABEL(this->numberOverlay), num.c_str());
    }
    updateA11y();
}

size_t SidebarPreviewPageEntry::getIndex() const { return this->index; }

void SidebarPreviewPageEntry::setCurrent(bool isCurrent) {
    this->current = isCurrent;
    this->selected = isCurrent;
    if (isCurrent) {
        gtk_widget_add_css_class(this->cardBox, "is-current");
    } else {
        gtk_widget_remove_css_class(this->cardBox, "is-current");
    }
    updateA11y();
}

void SidebarPreviewPageEntry::setMultiSelected(bool isMulti) {
    this->multiSelected = isMulti;
    if (isMulti) {
        gtk_widget_add_css_class(this->cardBox, "is-selected");
        gtk_widget_set_visible(this->selectBadge, TRUE);
    } else {
        gtk_widget_remove_css_class(this->cardBox, "is-selected");
        gtk_widget_set_visible(this->selectBadge, FALSE);
    }
    updateA11y();
}

void SidebarPreviewPageEntry::setDragging(bool dragging) {
    if (dragging) {
        gtk_widget_add_css_class(this->cardBox, "dnd-dragging");
    } else {
        gtk_widget_remove_css_class(this->cardBox, "dnd-dragging");
    }
}

void SidebarPreviewPageEntry::updateNumberingStyle() {
    const auto style = this->sidebar->getControl()->getSettings()->getSidebarNumberingStyle();
    gtk_widget_set_visible(this->numberLabel, style == SidebarNumberingStyle::NUMBER_BELOW_PREVIEW);
    const bool showOverlay = style == SidebarNumberingStyle::NUMBER_WITH_CIRCULAR_BACKGROUND ||
                             style == SidebarNumberingStyle::NUMBER_WITH_SQUARE_BACKGROUND;
    gtk_widget_set_visible(this->numberOverlay, showOverlay);
    gtk_widget_remove_css_class(this->numberOverlay, "circular-style");
    gtk_widget_remove_css_class(this->numberOverlay, "square-style");
    if (style == SidebarNumberingStyle::NUMBER_WITH_CIRCULAR_BACKGROUND) {
        gtk_widget_add_css_class(this->numberOverlay, "circular-style");
    } else if (style == SidebarNumberingStyle::NUMBER_WITH_SQUARE_BACKGROUND) {
        gtk_widget_add_css_class(this->numberOverlay, "square-style");
    }
}

void SidebarPreviewPageEntry::updateA11y() {
    if (!this->flowChild) {
        return;
    }
    const std::string label = this->current ? FS(_F("Page {1}, current page") % (this->index + 1)) :
                                              FS(_F("Page {1}") % (this->index + 1));
    gtk_accessible_update_property(GTK_ACCESSIBLE(this->flowChild), GTK_ACCESSIBLE_PROPERTY_LABEL, label.c_str(), -1);
    gtk_accessible_update_state(GTK_ACCESSIBLE(this->flowChild), GTK_ACCESSIBLE_STATE_SELECTED,
                                this->current || this->multiSelected, -1);
}

bool SidebarPreviewPageEntry::isSelected() const { return this->current || this->multiSelected; }

double SidebarPreviewPageEntry::getZoom() const { return getPreviewZoom(); }
