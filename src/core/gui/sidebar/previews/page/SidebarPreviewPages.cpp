#include "SidebarPreviewPages.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <utility>

#include "control/Control.h"
#include "control/ScrollHandler.h"
#include "control/pages/PageController.h"
#include "model/Document.h"
#include "util/PlaceholderString.h"
#include "util/Util.h"
#include "util/i18n.h"
#include "util/safe_casts.h"

#include "SidebarPreviewPageEntry.h"

namespace {
constexpr auto MENU_ID = "PreviewPagesContextMenu";
constexpr auto TOOLBAR_ID = "PreviewPagesToolbar";

struct XoppPageDragPayload {
    std::vector<size_t> sortedIndices;
};

GType pageDragPayloadType() {
    static GType type = g_boxed_type_register_static(
            "XoppPageDragPayload",
            [](gpointer p) -> gpointer { return new XoppPageDragPayload(*static_cast<XoppPageDragPayload*>(p)); },
            [](gpointer p) { delete static_cast<XoppPageDragPayload*>(p); });
    return type;
}

constexpr double DRAG_ICON_SCALE = 0.6;
constexpr size_t MAX_COLUMNS = 7;
}  // namespace

SidebarPreviewPages::SidebarPreviewPages(Control* control):
        SidebarPreviewBase(control, MENU_ID, TOOLBAR_ID), iconNameHelper(control->getSettings()) {
    gtk_widget_add_css_class(this->mainBox.get(), "pages-sidebar");

    this->flowBox = GTK_FLOW_BOX(gtk_flow_box_new());
    gtk_widget_set_name(GTK_WIDGET(this->flowBox), "pagesFlowBox");
    gtk_widget_add_css_class(GTK_WIDGET(this->flowBox), "pages-flowbox");
    gtk_flow_box_set_selection_mode(this->flowBox, GTK_SELECTION_NONE);
    gtk_flow_box_set_homogeneous(this->flowBox, FALSE);
    gtk_flow_box_set_column_spacing(this->flowBox, 6);
    gtk_flow_box_set_row_spacing(this->flowBox, 8);
    gtk_widget_set_valign(GTK_WIDGET(this->flowBox), GTK_ALIGN_START);
    gtk_widget_set_margin_top(GTK_WIDGET(this->flowBox), 8);
    gtk_widget_set_margin_bottom(GTK_WIDGET(this->flowBox), 10);
    gtk_widget_set_halign(GTK_WIDGET(this->flowBox), GTK_ALIGN_CENTER);

    this->reorder = std::make_unique<SidebarReorderDnd>(GTK_SCROLLED_WINDOW(this->scrollableBox.get()),
                                                        GTK_WIDGET(this->flowBox), pageDragPayloadType(),
                                                        static_cast<SidebarReorderDnd::Client&>(*this));

    // A selection that is not on screen does not count: the page actions follow
    for (size_t i = 0; i < this->mappingSignalIds.size(); ++i) {
        this->mappingSignalIds[i] = g_signal_connect_swapped(
                this->scrollableBox.get(), i == 0 ? "map" : "unmap",
                G_CALLBACK(+[](SidebarPreviewPages* self) { self->onMappingChanged(); }), this);
    }

    // Multi-selection summary bar (slides up right above the bottom toolbar)
    this->selectionRevealer = gtk_revealer_new();
    gtk_revealer_set_transition_type(GTK_REVEALER(this->selectionRevealer), GTK_REVEALER_TRANSITION_TYPE_SLIDE_UP);
    gtk_revealer_set_reveal_child(GTK_REVEALER(this->selectionRevealer), FALSE);

    GtkWidget* revBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(revBox), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    GtkWidget* selBar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(selBar, "sidebar-selection-bar");
    this->selectionLabel = gtk_label_new("");
    gtk_widget_add_css_class(this->selectionLabel, "caption");
    gtk_widget_add_css_class(this->selectionLabel, "numeric");
    gtk_widget_set_hexpand(this->selectionLabel, TRUE);
    gtk_label_set_xalign(GTK_LABEL(this->selectionLabel), 0.0f);
    gtk_box_append(GTK_BOX(selBar), this->selectionLabel);

    GtkWidget* btClear = gtk_button_new_from_icon_name("window-close-symbolic");
    gtk_widget_add_css_class(btClear, "flat");
    gtk_widget_add_css_class(btClear, "circular");
    gtk_widget_set_tooltip_text(btClear, _("Clear selection (Esc)"));
    g_signal_connect_swapped(btClear, "clicked",
                             G_CALLBACK(+[](SidebarPreviewPages* self) { self->clearMultiSelection(); }), this);
    gtk_box_append(GTK_BOX(selBar), btClear);
    gtk_box_append(GTK_BOX(revBox), selBar);
    gtk_revealer_set_child(GTK_REVEALER(this->selectionRevealer), revBox);
    gtk_box_insert_child_after(GTK_BOX(this->mainBox.get()), this->selectionRevealer, this->scrollableBox.get());

    // Keyboard shortcuts on pagesFlowBox
    GtkEventController* keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed",
                     G_CALLBACK(+[](GtkEventControllerKey*, guint keyval, guint, GdkModifierType state,
                                    gpointer data) -> gboolean {
                         auto* self = static_cast<SidebarPreviewPages*>(data);
                         const GdkModifierType mods =
                                 static_cast<GdkModifierType>(state & gtk_accelerator_get_default_mod_mask());
                         if (mods == GDK_CONTROL_MASK && (keyval == GDK_KEY_a || keyval == GDK_KEY_A)) {
                             self->selectAllPages();
                             return TRUE;
                         }
                         if (mods == GDK_ALT_MASK && keyval == GDK_KEY_Up) {
                             auto& pages = self->control->getPageController();
                             pages.movePagesTowardsBeginning(pages.selectedPages());
                             return TRUE;
                         }
                         if (mods == GDK_ALT_MASK && keyval == GDK_KEY_Down) {
                             auto& pages = self->control->getPageController();
                             pages.movePagesTowardsEnd(pages.selectedPages());
                             return TRUE;
                         }
                         if (mods == 0 && (keyval == GDK_KEY_Delete || keyval == GDK_KEY_BackSpace)) {
                             auto& pages = self->control->getPageController();
                             pages.deletePages(pages.selectedPages());
                             return TRUE;
                         }
                         if (mods == 0 && keyval == GDK_KEY_Escape) {
                             if (!self->multiSelectedIndices.empty()) {
                                 self->clearMultiSelection();
                                 return TRUE;
                             }
                             return FALSE;
                         }
                         return FALSE;
                     }),
                     this);
    gtk_widget_add_controller(GTK_WIDGET(this->flowBox), keys);
}

SidebarPreviewPages::~SidebarPreviewPages() {
    for (gulong id: this->mappingSignalIds) {
        g_signal_handler_disconnect(this->scrollableBox.get(), id);
    }
}

void SidebarPreviewPages::onMappingChanged() {
    // Not while the whole window goes away
    GtkRoot* root = gtk_widget_get_root(this->scrollableBox.get());
    if (root && gtk_widget_get_mapped(GTK_WIDGET(root))) {
        this->control->getPageController().updatePageActions();
    }
}

void SidebarPreviewPages::enableSidebar() {
    SidebarPreviewBase::enableSidebar();
    if (this->previews.empty()) {
        updatePreviews();
    }
    pageSelected(this->selectedEntry);
    // The list is mapped before the tab counts as shown
    onMappingChanged();
}

auto SidebarPreviewPages::getName() -> std::string { return _("Page Preview"); }

auto SidebarPreviewPages::getIconName() -> std::string { return this->iconNameHelper.iconName("sidebar-page-preview"); }

std::vector<size_t> SidebarPreviewPages::getSelectedPages() const {
    if (this->isDisplayed()) {
        return {this->multiSelectedIndices.begin(), this->multiSelectedIndices.end()};
    }
    return {};
}

void SidebarPreviewPages::setSelection(std::set<size_t> pages) {
    if (pages.size() < 2) {
        pages.clear();
    }
    this->multiSelectedIndices = std::move(pages);
    syncSelectionVisuals();
}

void SidebarPreviewPages::attachCardControllers(SidebarPreviewPageEntry* entry) {
    GtkWidget* flowChild = entry->getFlowChild();

    // Primary click (Click / Ctrl+Click / Shift+Click)
    GtkGesture* leftClick = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(leftClick), GDK_BUTTON_PRIMARY);
    g_signal_connect(leftClick, "released", G_CALLBACK(+[](GtkGestureClick* g, gint, gdouble, gdouble, gpointer data) {
                         auto* entry = static_cast<SidebarPreviewPageEntry*>(data);
                         const GdkModifierType mods =
                                 gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(g));
                         const bool ctrl = (mods & GDK_CONTROL_MASK) != 0;
                         const bool shift = (mods & GDK_SHIFT_MASK) != 0;
                         entry->sidebar->onCardActivated(entry->getIndex(), ctrl, shift);
                     }),
                     entry);
    gtk_widget_add_controller(flowChild, GTK_EVENT_CONTROLLER(leftClick));

    // Secondary click (preserve multi-selection if right-clicking inside it)
    GtkGesture* rightClick = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(rightClick), GDK_BUTTON_SECONDARY);
    g_signal_connect(rightClick, "pressed",
                     G_CALLBACK(+[](GtkGestureClick* g, gint, gdouble x, gdouble y, gpointer data) {
                         auto* entry = static_cast<SidebarPreviewPageEntry*>(data);
                         auto* self = entry->sidebar;
                         const size_t idx = entry->getIndex();
                         if (self->multiSelectedIndices.count(idx) == 0) {
                             self->onCardActivated(idx, false, false);
                         }
                         self->openPreviewContextMenu(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g)), x, y);
                     }),
                     entry);
    gtk_widget_add_controller(flowChild, GTK_EVENT_CONTROLLER(rightClick));

    // Keyboard activation on focused card
    GtkEventController* cardKeys = gtk_event_controller_key_new();
    g_signal_connect(cardKeys, "key-pressed",
                     G_CALLBACK(+[](GtkEventControllerKey*, guint keyval, guint, GdkModifierType state,
                                    gpointer data) -> gboolean {
                         auto* entry = static_cast<SidebarPreviewPageEntry*>(data);
                         auto* self = entry->sidebar;
                         const GdkModifierType mods =
                                 static_cast<GdkModifierType>(state & gtk_accelerator_get_default_mod_mask());
                         if ((mods & ~(GDK_CONTROL_MASK | GDK_SHIFT_MASK)) == 0 &&
                             (keyval == GDK_KEY_space || keyval == GDK_KEY_KP_Space)) {
                             self->onCardActivated(entry->getIndex(), (mods & GDK_CONTROL_MASK) != 0,
                                                   (mods & GDK_SHIFT_MASK) != 0);
                             return TRUE;
                         }
                         if (mods == 0 && (keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter)) {
                             self->onCardActivated(entry->getIndex(), false, false);
                             self->control->firePageSelected(entry->getIndex());
                             return TRUE;
                         }
                         if (keyval == GDK_KEY_Menu || (mods == GDK_SHIFT_MASK && keyval == GDK_KEY_F10)) {
                             self->openPreviewContextMenu(entry->getFlowChild(), 12.0, 12.0);
                             return TRUE;
                         }
                         return FALSE;
                     }),
                     entry);
    gtk_widget_add_controller(flowChild, cardKeys);
}

size_t SidebarPreviewPages::indexOf(GtkWidget* card) const {
    return static_cast<size_t>(gtk_flow_box_child_get_index(GTK_FLOW_BOX_CHILD(card)));
}

GdkContentProvider* SidebarPreviewPages::prepareDrag(GtkWidget* item) {
    const size_t idx = indexOf(item);
    // A card outside the selection is dragged alone
    if (this->multiSelectedIndices.count(idx) == 0) {
        this->activeDraggedIndices = {idx};
    } else {
        this->activeDraggedIndices.assign(this->multiSelectedIndices.begin(), this->multiSelectedIndices.end());
    }
    XoppPageDragPayload payload;
    payload.sortedIndices = this->activeDraggedIndices;
    return gdk_content_provider_new_typed(pageDragPayloadType(), &payload);
}

void SidebarPreviewPages::dragStarted(GtkWidget*) {
    for (size_t idx: this->activeDraggedIndices) {
        if (idx < this->previews.size()) {
            static_cast<SidebarPreviewPageEntry*>(this->previews[idx].get())->setDragging(true);
        }
    }
}

GtkWidget* SidebarPreviewPages::createDragIcon(GtkWidget* item) const {
    const size_t count = this->activeDraggedIndices.size();
    GtkWidget* icon = gtk_overlay_new();
    gtk_widget_add_css_class(icon, "page-drag-icon");
    gtk_overlay_set_child(GTK_OVERLAY(icon), this->previews[indexOf(item)]->createThumbnailCopy(DRAG_ICON_SCALE));
    if (count > 1) {
        gtk_widget_add_css_class(icon, "is-stack");
        GtkWidget* badge = gtk_label_new(std::to_string(count).c_str());
        for (const char* cssClass: {"drag-count-badge", "numeric"}) {
            gtk_widget_add_css_class(badge, cssClass);
        }
        gtk_widget_set_halign(badge, GTK_ALIGN_END);
        gtk_widget_set_valign(badge, GTK_ALIGN_END);
        gtk_overlay_add_overlay(GTK_OVERLAY(icon), badge);
    }
    return icon;
}

void SidebarPreviewPages::dragEnded() {
    // All of them: the dragged ones may have moved
    for (auto& preview: this->previews) {
        static_cast<SidebarPreviewPageEntry*>(preview.get())->setDragging(false);
    }
    this->activeDraggedIndices.clear();
}

std::optional<SidebarReorderDnd::Line> SidebarPreviewPages::getDropLine(const GValue* value, double x, double y) const {
    const auto* payload = value ? static_cast<const XoppPageDragPayload*>(g_value_get_boxed(value)) : nullptr;
    const std::vector<size_t>& dragged = payload ? payload->sortedIndices : this->activeDraggedIndices;
    const auto [insertBefore, line] = findDropPosition(x, y);
    if (dragged.empty() || isNoOpDrop(dragged, insertBefore)) {
        return std::nullopt;
    }
    return line;
}

bool SidebarPreviewPages::drop(const GValue* value, double x, double y) {
    const auto* payload = static_cast<const XoppPageDragPayload*>(g_value_get_boxed(value));
    if (!payload || payload->sortedIndices.empty()) {
        return false;
    }
    const size_t insertBefore = findDropPosition(x, y).first;
    if (isNoOpDrop(payload->sortedIndices, insertBefore)) {
        return false;
    }
    this->control->getPageController().movePages(payload->sortedIndices, insertBefore);
    return true;
}

void SidebarPreviewPages::updatePreviews() {
    this->reorder->cancelDrag();
    this->previews.clear();
    this->multiSelectedIndices.clear();
    this->anchorIndex.reset();

    Document* doc = this->getControl()->getDocument();
    doc->lock_shared();
    size_t len = doc->getPageCount();
    for (size_t i = 0; i < len; i++) {
        auto p = std::make_unique<SidebarPreviewPageEntry>(this, doc->getPage(i), i);
        attachCardControllers(p.get());
        gtk_flow_box_append(this->flowBox, p->getFlowChild());
        this->previews.emplace_back(std::move(p));
    }
    doc->unlock_shared();

    limitColumns();
    syncSelectionVisuals();
    layout();
}

void SidebarPreviewPages::limitColumns() {
    // GtkFlowBox keeps space for every column that fits, also for those it has no card for
    const size_t columns = std::clamp<size_t>(this->previews.size(), 1, MAX_COLUMNS);
    gtk_flow_box_set_max_children_per_line(this->flowBox, static_cast<guint>(columns));
}

void SidebarPreviewPages::pageSizeChanged(size_t page) {
    if (page == npos || page >= this->previews.size()) {
        return;
    }
    auto& p = this->previews[page];
    p->updateSize();
    p->repaint();
    layout();
}

void SidebarPreviewPages::pageChanged(size_t page) {
    if (page == npos || page >= this->previews.size()) {
        return;
    }
    this->previews[page]->repaint();
}

void SidebarPreviewPages::pageDeleted(size_t page) {
    if (page >= previews.size()) {
        return;
    }

    this->reorder->cancelDrag();
    previews.erase(previews.begin() + as_signed(page));

    renumberPages([page](size_t idx) -> std::optional<size_t> {
        if (idx == page) {
            return std::nullopt;
        }
        return idx > page ? idx - 1 : idx;
    });
    layout();
}

void SidebarPreviewPages::pageInserted(size_t page) {
    this->reorder->cancelDrag();
    Document* doc = control->getDocument();
    doc->lock_shared();
    auto p = std::make_unique<SidebarPreviewPageEntry>(this, doc->getPage(page), page);
    doc->unlock_shared();

    attachCardControllers(p.get());
    gtk_flow_box_insert(this->flowBox, p->getFlowChild(), static_cast<int>(page));
    this->previews.insert(this->previews.begin() + as_signed(page), std::move(p));

    renumberPages([page](size_t idx) { return idx >= page ? idx + 1 : idx; });
    layout();
}

void SidebarPreviewPages::pageMoved(size_t oldPos, size_t newPos) {
    if (oldPos == newPos || oldPos >= this->previews.size() || newPos >= this->previews.size()) {
        return;
    }

    this->reorder->cancelDrag();
    auto moved = std::move(this->previews[oldPos]);
    GtkWidget* flowChild = static_cast<SidebarPreviewPageEntry*>(moved.get())->getFlowChild();

    // Move widget in-place while preserving rendered Cairo thumbnail buffer.
    g_object_ref(flowChild);
    gtk_flow_box_remove(this->flowBox, flowChild);
    gtk_flow_box_insert(this->flowBox, flowChild, static_cast<int>(newPos));
    g_object_unref(flowChild);

    if (oldPos < newPos) {
        for (size_t i = oldPos; i < newPos; ++i) {
            this->previews[i] = std::move(this->previews[i + 1]);
        }
    } else {
        for (size_t i = oldPos; i > newPos; --i) {
            this->previews[i] = std::move(this->previews[i - 1]);
        }
    }
    this->previews[newPos] = std::move(moved);

    renumberPages([oldPos, newPos](size_t idx) { return pageNumberAfterMove(idx, oldPos, newPos); });
    layout();
}

void SidebarPreviewPages::renumberPages(const std::function<std::optional<size_t>(size_t)>& renumber) {
    if (this->selectedEntry != npos) {
        this->selectedEntry = renumber(this->selectedEntry).value_or(npos);
    }
    if (this->anchorIndex) {
        this->anchorIndex = renumber(*this->anchorIndex);
    }
    std::set<size_t> selection;
    for (size_t idx: this->multiSelectedIndices) {
        if (auto moved = renumber(idx)) {
            selection.insert(*moved);
        }
    }
    updateIndices();
    setSelection(std::move(selection));
}

void SidebarPreviewPages::pageSelected(size_t page) {
    const bool changed = page != this->selectedEntry;
    this->selectedEntry = page;
    // Going to a page outside the selection drops it
    if (changed && !this->multiSelectedIndices.empty() && this->multiSelectedIndices.count(page) == 0) {
        this->anchorIndex = page;
        setSelection({});
        this->control->getPageController().updatePageActions();
    }
    if (!this->enabled) {
        return;
    }
    syncSelectionVisuals();
    if (this->selectedEntry != npos && this->selectedEntry < this->previews.size()) {
        requestScrollToPreview();
    }
}

void SidebarPreviewPages::onCardActivated(size_t index, bool ctrlHeld, bool shiftHeld) {
    if (index >= this->previews.size()) {
        return;
    }

    std::set<size_t> picked;
    const size_t rangeStart = this->anchorIndex.value_or(this->selectedEntry);
    if (shiftHeld && rangeStart < this->previews.size()) {
        const size_t a = std::min(rangeStart, index);
        const size_t b = std::max(rangeStart, index);
        if (ctrlHeld) {
            picked = this->multiSelectedIndices;
        }
        for (size_t i = a; i <= b; ++i) {
            picked.insert(i);
        }
    } else if (ctrlHeld) {
        picked = this->multiSelectedIndices;
        if (picked.empty() && this->selectedEntry != npos && this->selectedEntry < this->previews.size()) {
            picked.insert(this->selectedEntry);
        }
        if (picked.count(index) == 0) {
            picked.insert(index);
        } else if (picked.size() > 1) {
            picked.erase(index);
        }
        this->anchorIndex = index;
    } else {
        picked = {index};
        this->anchorIndex = index;
    }

    // One page picked alone is gone to: the current page is the selection then
    if (picked.size() == 1) {
        auto* entry = static_cast<SidebarPreviewPageEntry*>(this->previews[*picked.begin()].get());
        if (this->control->getCurrentPageNo() != *picked.begin()) {
            this->control->getScrollHandler()->jumpToPage(entry->getPage());
        }
        this->control->firePageSelected(entry->getPage());
    }

    setSelection(std::move(picked));
    this->control->getPageController().updatePageActions();
}

void SidebarPreviewPages::clearMultiSelection() {
    setSelection({});
    this->control->getPageController().updatePageActions();
}

void SidebarPreviewPages::selectAllPages() {
    std::set<size_t> all;
    for (size_t i = 0; i < this->previews.size(); ++i) {
        all.insert(i);
    }
    setSelection(std::move(all));
    this->control->getPageController().updatePageActions();
}

void SidebarPreviewPages::syncSelectionVisuals() {
    const bool showMulti = !this->multiSelectedIndices.empty();
    for (size_t i = 0; i < this->previews.size(); ++i) {
        auto* entry = static_cast<SidebarPreviewPageEntry*>(this->previews[i].get());
        entry->setCurrent(i == this->selectedEntry);
        entry->setMultiSelected(this->multiSelectedIndices.count(i) != 0);
    }
    if (showMulti) {
        const std::string text = FS(_F("{1} selected") % this->multiSelectedIndices.size());
        gtk_label_set_text(GTK_LABEL(this->selectionLabel), text.c_str());
    }
    gtk_revealer_set_reveal_child(GTK_REVEALER(this->selectionRevealer), showMulti);
}

void SidebarPreviewPages::updateIndices() {
    for (size_t i = 0; i < this->previews.size(); ++i) {
        static_cast<SidebarPreviewPageEntry*>(this->previews[i].get())->setIndex(i);
    }
    limitColumns();
}

bool SidebarPreviewPages::isNoOpDrop(const std::vector<size_t>& dragged, size_t insertBefore) const {
    if (this->previews.size() <= 1 || dragged.empty() || insertBefore > this->previews.size()) {
        return true;
    }
    size_t leftCount = 0;
    for (size_t idx: dragged) {
        if (idx < insertBefore) {
            ++leftCount;
        }
    }
    const size_t destStart = insertBefore - leftCount;
    for (size_t i = 0; i < dragged.size(); ++i) {
        if (dragged[i] != destStart + i) {
            return false;
        }
    }
    return true;
}

std::pair<size_t, SidebarReorderDnd::Line> SidebarPreviewPages::findDropPosition(double x, double y) const {
    std::vector<graphene_rect_t> cards;
    cards.reserve(this->previews.size());
    for (const auto& preview: this->previews) {
        cards.push_back(this->reorder->getBounds(preview->getWidget()).value_or(graphene_rect_t{}));
    }
    return SidebarReorderDnd::findGridPosition(cards, x, y);
}
